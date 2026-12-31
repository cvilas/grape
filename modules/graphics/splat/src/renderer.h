//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>

#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_video.h>

#include "gpu.h"
#include "grape/compiler_attributes.h"
#include "grape/splat/depth_sort.h"
#include "grape/splat/examiner_camera.h"
#include "grape/splat/math.h"
#include "grape/splat/splat.h"

namespace grape::splat {

//=================================================================================================
/// Draws a scene of gaussians or points into a window with the SDL3 GPU API. See renderer.cpp.
class Renderer {
public:
  /// @param window Window to draw into
  explicit Renderer(SDL_Window* window GRAPE_LIFETIMEBOUND);

  /// Replace the scene
  void setScene(std::span<const Splat> splats);

  /// Draw a frame. Blocks to synchronise with display refresh.
  /// @param camera The view
  /// @param positions Centres of the splats in the scene, for sorting
  /// @return true if a frame was submitted for presentation
  [[nodiscard]] auto render(const ExaminerCamera& camera, std::span<const Vec3> positions) -> bool;

  ~Renderer();
  Renderer(const Renderer&) = delete;
  Renderer(Renderer&&) = delete;
  auto operator=(const Renderer&) = delete;
  auto operator=(Renderer&&) = delete;

private:
  SDL_Window* window_;
  std::unique_ptr<SDL_GPUDevice, void (*)(SDL_GPUDevice*)> device_{ nullptr, SDL_DestroyGPUDevice };
  gpu::WindowClaim claim_;
  gpu::Pipeline splat_pipeline_;
  gpu::Pipeline point_pipeline_;
  SDL_GPUTextureFormat depth_format_{ SDL_GPU_TEXTUREFORMAT_INVALID };

  std::uint32_t num_splats_{ 0 };
  bool is_point_cloud_{ false };        // splat_buffer_ holds GpuPoint, drawn by point_pipeline_
  gpu::Buffer splat_buffer_;            // GpuSplat or GpuPoint per splat. Uploaded once per scene
  gpu::Buffer order_buffer_;            // Gaussian indices, far to near. Uploaded after every sort
  gpu::TransferBuffer order_transfer_;  // Staging area for order_buffer_ uploads
  std::uint32_t draw_count_{ 0 };       // Number of gaussians in order_buffer_
  DepthSorter sorter_;
  std::optional<Mat4> sorted_view_;  // The view that order_buffer_ is sorted for
  gpu::Texture depth_texture_;       // For point_pipeline_. Matches the swapchain size
  std::pair<std::uint32_t, std::uint32_t> depth_size_{ 0, 0 };
};

}  // namespace grape::splat
