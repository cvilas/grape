//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

// Renderer for the splat viewer.
//
// How a frame of gaussians is drawn (see docs/gaussian_splatting.md for the theory):
//
//   1. At load time, each splat's 3D covariance is computed once on the CPU (toGpuSplat) and the
//      whole scene is uploaded to a GPU storage buffer in chunks. It never changes after that.
//   2. Whenever the camera moves, a worker thread sorts the splats far-to-near (AsyncSorter). The
//      resulting list of indices is uploaded to a second storage buffer.
//   3. One instanced draw call renders a 4-vertex quad per splat, in sorted order. The vertex
//      shader (shaders/splat.vert) projects the 3D gaussian to a 2D ellipse on screen and sizes
//      the quad to cover it. The fragment shader (shaders/splat.frag) evaluates the gaussian at
//      each pixel and outputs its colour weighted by opacity.
//   4. The GPU's fixed-function blender composites the quads with the 'over' operator. Because
//      they arrive far-to-near, each one correctly covers what is behind it. There is no depth
//      buffer.
//
// Point clouds (all splats of zero scale) take a simpler path. Each point is uploaded as position
// and colour only (toGpuPoint), and drawn as one opaque pixel with a depth test
// (shaders/point.vert). Draw order does not matter, so there is no sorting, and points hidden
// behind others cost little.

#include "renderer.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <span>
#include <utility>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_gpu.h>

#include "grape/exception.h"

// SPIR-V shader binaries generated at build time. See CMakeLists.txt
#include "point_frag_spv.h"
#include "point_vert_spv.h"
#include "splat_frag_spv.h"
#include "splat_vert_spv.h"

namespace {

using grape::splat::Splat;

//=================================================================================================
// GPU data layouts. Must match declarations in shaders (std430/std140 rules)
//=================================================================================================

//-------------------------------------------------------------------------------------------------
/// One splat, as the vertex shader sees it. The covariance replaces scale and rotation, because
/// that is what projection needs (see covariance()). It is symmetric, so 6 numbers suffice.
struct GpuSplat {
  std::array<float, 3> position{};
  std::uint32_t rgba{ 0 };       // RGBA8 packed, R in the least significant byte
  std::array<float, 3> cov_a{};  // Σxx, Σxy, Σxz
  float pad0{ 0.F };             // std430 aligns vec3 to 16 bytes
  std::array<float, 3> cov_b{};  // Σyy, Σyz, Σzz
  float pad1{ 0.F };
};
static_assert(sizeof(GpuSplat) == 48);  // NOLINT(cppcoreguidelines-avoid-magic-numbers)

//-------------------------------------------------------------------------------------------------
/// One point (a splat of zero scale), as shaders/point.vert sees it
struct GpuPoint {
  std::array<float, 3> position{};
  std::uint32_t rgba{ 0 };  // RGBA8 packed, R in the least significant byte
};
static_assert(sizeof(GpuPoint) == 16);  // NOLINT(cppcoreguidelines-avoid-magic-numbers)

//-------------------------------------------------------------------------------------------------
/// Per-frame camera parameters
struct CameraUniforms {
  std::array<float, 16> view{};  // NOLINT(cppcoreguidelines-avoid-magic-numbers)
  std::array<float, 2> focal{};
  std::array<float, 2> viewport{};
};
static_assert(sizeof(CameraUniforms) == 80);  // NOLINT(cppcoreguidelines-avoid-magic-numbers)

//-------------------------------------------------------------------------------------------------
/// @return Colour packed as RGBA8, R in the least significant byte
auto packRgba(const grape::splat::Rgba& color) -> std::uint32_t {
  // NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)
  return static_cast<std::uint32_t>(color.r) | (static_cast<std::uint32_t>(color.g) << 8U) |
         (static_cast<std::uint32_t>(color.b) << 16U) |
         (static_cast<std::uint32_t>(color.a) << 24U);
  // NOLINTEND(cppcoreguidelines-avoid-magic-numbers)
}

//-------------------------------------------------------------------------------------------------
auto toGpuPoint(const Splat& splat) -> GpuPoint {
  return {
    .position = { splat.position(0), splat.position(1), splat.position(2) },
    .rgba = packRgba(splat.color),
  };
}

//-------------------------------------------------------------------------------------------------
auto toGpuSplat(const Splat& splat) -> GpuSplat {
  const auto cov = covariance(splat);
  // NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)
  return {
    .position = { splat.position(0), splat.position(1), splat.position(2) },
    .rgba = packRgba(splat.color),
    .cov_a = { cov.at(0), cov.at(1), cov.at(2) },
    .pad0 = 0.F,
    .cov_b = { cov.at(3), cov.at(4), cov.at(5) },
    .pad1 = 0.F,
  };
  // NOLINTEND(cppcoreguidelines-avoid-magic-numbers)
}

//-------------------------------------------------------------------------------------------------
/// Create a GPU buffer holding convert(splat) for each splat. Converts straight into a small
/// staging buffer, so that no full size copy of the scene exists on the CPU.
template <typename GpuRecord>
auto uploadScene(SDL_GPUDevice* device, std::span<const Splat> splats,
                 GpuRecord (*convert)(const Splat&)) -> grape::splat::gpu::Buffer {
  static constexpr auto CHUNK_RECORDS = std::size_t{ 1 } << 20U;
  const auto size_bytes = splats.size() * sizeof(GpuRecord);
  auto buffer = grape::splat::gpu::createStorageBuffer(device, size_bytes);
  grape::splat::gpu::uploadInChunks(
      device, buffer.get(), size_bytes, CHUNK_RECORDS * sizeof(GpuRecord),
      [splats, convert](std::span<std::byte> chunk, std::size_t offset) {
        const auto first = offset / sizeof(GpuRecord);
        for (auto i = 0UZ; i < chunk.size() / sizeof(GpuRecord); ++i) {
          const auto record = convert(splats.at(first + i));
          std::memcpy(chunk.subspan(i * sizeof(GpuRecord)).data(), &record, sizeof(GpuRecord));
        }
      });
  return buffer;
}

//-------------------------------------------------------------------------------------------------
/// Create the pipeline for gaussians (blended, in sorted order) or, given a depth buffer format,
/// for points (opaque, depth tested)
auto createPipeline(SDL_GPUDevice* device GRAPE_LIFETIMEBOUND, SDL_Window* window,
                    std::optional<SDL_GPUTextureFormat> depth_format)
    -> grape::splat::gpu::Pipeline {
  using grape::splat::gpu::createShader;
  const auto is_opaque = depth_format.has_value();
  // Vertex shader reads storage buffers (splats and order, or points) and 1 uniform buffer (camera)
  const auto vert = is_opaque ?
                        createShader(device, POINT_VERT_SPV, SDL_GPU_SHADERSTAGE_VERTEX, 1, 1) :
                        createShader(device, SPLAT_VERT_SPV, SDL_GPU_SHADERSTAGE_VERTEX, 2, 1);
  const auto frag = is_opaque ?
                        createShader(device, POINT_FRAG_SPV, SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0) :
                        createShader(device, SPLAT_FRAG_SPV, SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0);

  // The 'over' operator for premultiplied colour: result = src + (1 - src_alpha) * dst.
  // Drawn far-to-near, each splat lets through (1 - alpha) of whatever is behind it.
  const auto color_target = SDL_GPUColorTargetDescription{
    .format = SDL_GetGPUSwapchainTextureFormat(device, window),
    .blend_state = {
        .src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
        .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
        .color_blend_op = SDL_GPU_BLENDOP_ADD,
        .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
        .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
        .alpha_blend_op = SDL_GPU_BLENDOP_ADD,
        .color_write_mask = 0,
        .enable_blend = not is_opaque,
        .enable_color_write_mask = false,
        .padding1 = 0,
        .padding2 = 0,
    },
  };
  // No vertex buffers: the vertex shaders read storage buffers. Gaussians are quads (triangle
  // strips) with corners computed from gl_VertexIndex; points are single vertices.
  auto info = SDL_GPUGraphicsPipelineCreateInfo{};
  info.vertex_shader = vert.get();
  info.fragment_shader = frag.get();
  info.primitive_type =
      is_opaque ? SDL_GPU_PRIMITIVETYPE_POINTLIST : SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP;
  info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
  info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
  info.target_info.color_target_descriptions = &color_target;
  info.target_info.num_color_targets = 1;
  if (is_opaque) {
    // Depth is reversed (see point.vert): nearer is greater
    info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_GREATER;
    info.depth_stencil_state.enable_depth_test = true;
    info.depth_stencil_state.enable_depth_write = true;
    info.target_info.depth_stencil_format = *depth_format;
    info.target_info.has_depth_stencil_target = true;
  }

  auto* pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
  if (pipeline == nullptr) {
    grape::panic(std::format("SDL_CreateGPUGraphicsPipeline: {}", SDL_GetError()));
  }
  return { device, pipeline };
}

}  // namespace

namespace grape::splat {

//-------------------------------------------------------------------------------------------------
Renderer::Renderer(SDL_Window* window, AsyncSorter::ResultCallback&& on_sort_result)
  : window_(window), on_sort_result_(std::move(on_sort_result)) {
  static constexpr auto DEBUG_MODE = false;
  // NOLINTNEXTLINE(bugprone-signed-bitwise) - SDL flag macro
  device_.reset(SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, DEBUG_MODE, nullptr));
  if (device_ == nullptr) {
    panic(std::format("SDL_CreateGPUDevice (SPIR-V/Vulkan required): {}", SDL_GetError()));
  }
  claim_ = std::make_unique<gpu::WindowClaim>(device_.get(), window_);
  // Render at most one frame ahead of the display, for least lag between input and image
  if (not SDL_SetGPUAllowedFramesInFlight(device_.get(), 1)) {
    panic(std::format("SDL_SetGPUAllowedFramesInFlight: {}", SDL_GetError()));
  }
  depth_format_ = SDL_GPUTextureSupportsFormat(device_.get(), SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
                                               SDL_GPU_TEXTURETYPE_2D,
                                               // NOLINTNEXTLINE(bugprone-signed-bitwise)
                                               SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET) ?
                      SDL_GPU_TEXTUREFORMAT_D32_FLOAT :
                      SDL_GPU_TEXTUREFORMAT_D24_UNORM;
  splat_pipeline_ = createPipeline(device_.get(), window_, std::nullopt);
  point_pipeline_ = createPipeline(device_.get(), window_, depth_format_);
}

//-------------------------------------------------------------------------------------------------
Renderer::~Renderer() = default;

//-------------------------------------------------------------------------------------------------
void Renderer::setScene(std::span<const Splat> splats,
                        std::shared_ptr<const std::vector<Vec3>> positions) {
  sorter_.reset();
  requested_view_.reset();
  draw_count_ = 0;
  splat_buffer_.reset();
  order_buffer_.reset();
  order_transfer_.reset();
  depth_texture_.reset();
  depth_size_ = { 0, 0 };
  num_splats_ = static_cast<std::uint32_t>(splats.size());
  is_point_cloud_ = not splats.empty() and isPointCloud(splats);
  if (splats.empty()) {
    return;
  }
  if (is_point_cloud_) {
    // Opaque and depth tested, so drawn in any order without sorting
    splat_buffer_ = uploadScene(device_.get(), splats, toGpuPoint);
    return;
  }
  splat_buffer_ = uploadScene(device_.get(), splats, toGpuSplat);
  const auto order_size = splats.size() * sizeof(std::uint32_t);
  order_buffer_ = gpu::createStorageBuffer(device_.get(), order_size);
  order_transfer_ = gpu::createTransferBuffer(device_.get(), order_size);
  sorter_ = std::make_unique<AsyncSorter>(std::move(positions),
                                          AsyncSorter::ResultCallback{ on_sort_result_ });
}

//-------------------------------------------------------------------------------------------------
auto Renderer::render(const ExaminerCamera& camera, bool view_changed) -> bool {
  // Ask for a re-sort when the view changes, and collect the result when it is ready. Until then,
  // keep drawing with the previous order. It is slightly stale during fast motion, but the error
  // is rarely visible.
  const auto view = camera.viewMatrix();
  if (sorter_ != nullptr and requested_view_ != view) {
    sorter_->request(view);
    requested_view_ = view;
  }
  const auto has_new_order = (sorter_ != nullptr) and sorter_->hasResult();
  if (not view_changed and not has_new_order) {
    return false;
  }

  auto* cmd = gpu::acquireCommandBuffer(device_.get());
  if (has_new_order) {
    sorter_->take([&](std::span<const std::uint32_t> order) {
      draw_count_ = static_cast<std::uint32_t>(order.size());
      if (not order.empty()) {
        gpu::upload(device_.get(), cmd, order_transfer_.get(), order_buffer_.get(),
                    std::as_bytes(order));
      }
    });
  }

  SDL_GPUTexture* swapchain = nullptr;
  auto width = std::uint32_t{ 0 };
  auto height = std::uint32_t{ 0 };
  if (not SDL_WaitAndAcquireGPUSwapchainTexture(cmd, window_, &swapchain, &width, &height)) {
    SDL_CancelGPUCommandBuffer(cmd);
    panic(std::format("SDL_WaitAndAcquireGPUSwapchainTexture: {}", SDL_GetError()));
  }
  if (swapchain == nullptr) {
    // Window is minimised or otherwise not presentable. Still submit any pending uploads.
    std::ignore = SDL_SubmitGPUCommandBuffer(cmd);
    return false;
  }

  // Everything the vertex shaders need to know about the camera
  const auto focal = camera.focalLengthPx(static_cast<float>(height));
  const auto uniforms = CameraUniforms{
    .view = view.m,
    .focal = { focal, focal },
    .viewport = { static_cast<float>(width), static_cast<float>(height) },
  };
  SDL_PushGPUVertexUniformData(cmd, 0, &uniforms, sizeof(uniforms));

  auto target = SDL_GPUColorTargetInfo{};
  target.texture = swapchain;
  target.clear_color = SDL_FColor{ .r = 0.F, .g = 0.F, .b = 0.F, .a = 1.F };
  target.load_op = SDL_GPU_LOADOP_CLEAR;
  target.store_op = SDL_GPU_STOREOP_STORE;
  auto depth_target = SDL_GPUDepthStencilTargetInfo{};
  if (is_point_cloud_) {
    if (depth_size_ != std::pair{ width, height }) {
      depth_texture_ = gpu::createDepthTexture(device_.get(), depth_format_, width, height);
      depth_size_ = { width, height };
    }
    depth_target.texture = depth_texture_.get();
    depth_target.clear_depth = 0.F;  // reversed depth: 0 is infinitely far
    depth_target.load_op = SDL_GPU_LOADOP_CLEAR;
    depth_target.store_op = SDL_GPU_STOREOP_DONT_CARE;
    depth_target.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth_target.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
  }
  auto* pass = SDL_BeginGPURenderPass(cmd, &target, 1, is_point_cloud_ ? &depth_target : nullptr);
  if (is_point_cloud_) {
    // One vertex per point, in any order
    SDL_BindGPUGraphicsPipeline(pass, point_pipeline_.get());
    // NOLINTNEXTLINE(misc-const-correctness) - SDL requires a mutable SDL_GPUBuffer pointer
    auto* const buffer = splat_buffer_.get();
    SDL_BindGPUVertexStorageBuffers(pass, 0, &buffer, 1);
    SDL_DrawGPUPrimitives(pass, num_splats_, 1, 0, 0);
  } else if (draw_count_ > 0) {
    // One instance per gaussian, 4 vertices (a triangle strip quad) per instance. Instance i draws
    // gaussian order[i], so gaussians are drawn far to near.
    SDL_BindGPUGraphicsPipeline(pass, splat_pipeline_.get());
    const auto buffers = std::array{ splat_buffer_.get(), order_buffer_.get() };
    SDL_BindGPUVertexStorageBuffers(pass, 0, buffers.data(), buffers.size());
    static constexpr auto VERTICES_PER_SPLAT = 4U;
    SDL_DrawGPUPrimitives(pass, VERTICES_PER_SPLAT, draw_count_, 0, 0);
  }
  SDL_EndGPURenderPass(pass);
  gpu::submit(cmd);
  return true;
}

}  // namespace grape::splat
