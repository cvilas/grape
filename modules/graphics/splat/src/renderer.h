//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_video.h>

#include "async_sorter.h"
#include "gpu.h"
#include "grape/compiler_attributes.h"
#include "grape/splat/examiner_camera.h"
#include "grape/splat/math.h"
#include "grape/splat/splat.h"

namespace grape::splat {

//=================================================================================================
/// Draws a scene of gaussians or points into a window with the SDL3 GPU API. See renderer.cpp.
class Renderer {
public:
  /// @param window Window to draw into
  /// @param on_sort_result Called on a worker thread when a new draw order is ready to render
  Renderer(SDL_Window* window GRAPE_LIFETIMEBOUND, AsyncSorter::ResultCallback&& on_sort_result);

  /// Replace the scene
  /// @param splats The scene
  /// @param positions Splat centres, shared with the depth sorter
  void setScene(std::span<const Splat> splats, std::shared_ptr<const std::vector<Vec3>> positions);

  /// Draw a frame if the view changed or a new draw order is ready. Blocks to synchronise with
  /// display refresh when it draws.
  /// @param camera The view
  /// @param view_changed true if the camera or window changed since the last call
  /// @return true if a frame was submitted for presentation
  [[nodiscard]] auto render(const ExaminerCamera& camera, bool view_changed) -> bool;

  ~Renderer();
  Renderer(const Renderer&) = delete;
  Renderer(Renderer&&) = delete;
  auto operator=(const Renderer&) = delete;
  auto operator=(Renderer&&) = delete;

private:
  SDL_Window* window_;
  std::unique_ptr<SDL_GPUDevice, void (*)(SDL_GPUDevice*)> device_{ nullptr, SDL_DestroyGPUDevice };
  std::unique_ptr<gpu::WindowClaim> claim_;
  gpu::Pipeline splat_pipeline_;
  gpu::Pipeline point_pipeline_;
  SDL_GPUTextureFormat depth_format_{ SDL_GPU_TEXTUREFORMAT_INVALID };
  AsyncSorter::ResultCallback on_sort_result_;

  std::uint32_t num_splats_{ 0 };
  bool is_point_cloud_{ false };        // splat_buffer_ holds GpuPoint, drawn by point_pipeline_
  gpu::Buffer splat_buffer_;            // GpuSplat or GpuPoint per splat. Uploaded once per scene
  gpu::Buffer order_buffer_;            // Gaussian indices, far to near. Uploaded after every sort
  gpu::TransferBuffer order_transfer_;  // Staging area for order_buffer_ uploads
  std::uint32_t draw_count_{ 0 };       // Number of gaussians in order_buffer_
  std::unique_ptr<AsyncSorter> sorter_;
  std::optional<Mat4> requested_view_;
  gpu::Texture depth_texture_;  // For point_pipeline_. Matches the swapchain size
  std::pair<std::uint32_t, std::uint32_t> depth_size_{ 0, 0 };
};

}  // namespace grape::splat
