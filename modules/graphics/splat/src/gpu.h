//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

// Thin RAII wrappers over the SDL3 GPU API.
//
// This is plumbing: none of it is specific to gaussian splatting. It is kept out of renderer.cpp
// so that the renderer reads as a description of the algorithm. Every function panics on failure.

#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <memory>
#include <span>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_video.h>

#include "grape/compiler_attributes.h"
#include "grape/exception.h"

namespace grape::splat::gpu {

//-------------------------------------------------------------------------------------------------
/// Initialises the SDL video subsystem for the lifetime of the object
struct SdlVideo {
  SdlVideo();
  ~SdlVideo();
  SdlVideo(const SdlVideo&) = delete;
  SdlVideo(SdlVideo&&) = delete;
  auto operator=(const SdlVideo&) = delete;
  auto operator=(SdlVideo&&) = delete;
};

//-------------------------------------------------------------------------------------------------
/// Panic with the SDL error if a call returned false
inline void check(bool ok, const char* function) {
  if (not ok) {
    panic(std::format("{}: {}", function, SDL_GetError()));
  }
}

/// @return ptr, or panics with the SDL error if it is nullptr
template <typename T>
auto check(T* ptr GRAPE_LIFETIMEBOUND, const char* function) -> T* {
  check(ptr != nullptr, function);
  return ptr;
}

//-------------------------------------------------------------------------------------------------
/// Owns a resource created from a GPU device
template <auto Release>
struct Releaser {
  SDL_GPUDevice* device{ nullptr };
  template <typename T>
  void operator()(T* handle) const {
    Release(device, handle);
  }
};
using Shader = std::unique_ptr<SDL_GPUShader, Releaser<SDL_ReleaseGPUShader>>;
using Pipeline = std::unique_ptr<SDL_GPUGraphicsPipeline, Releaser<SDL_ReleaseGPUGraphicsPipeline>>;
using Buffer = std::unique_ptr<SDL_GPUBuffer, Releaser<SDL_ReleaseGPUBuffer>>;
using TransferBuffer =
    std::unique_ptr<SDL_GPUTransferBuffer, Releaser<SDL_ReleaseGPUTransferBuffer>>;
using Texture = std::unique_ptr<SDL_GPUTexture, Releaser<SDL_ReleaseGPUTexture>>;
/// A window bound to a GPU device for presentation. Does not own the window itself.
using WindowClaim = std::unique_ptr<SDL_Window, Releaser<SDL_ReleaseWindowFromGPUDevice>>;

/// Bind a window to a GPU device for presentation
auto claimWindow(SDL_GPUDevice* device, SDL_Window* window) -> WindowClaim;

/// Create a shader from a SPIR-V binary
auto createShader(SDL_GPUDevice* device, std::span<const std::uint32_t> spirv,
                  SDL_GPUShaderStage stage, std::uint32_t num_storage_buffers,
                  std::uint32_t num_uniform_buffers) -> Shader;

/// Create a GPU buffer that shaders can read as a storage buffer
auto createStorageBuffer(SDL_GPUDevice* device, std::size_t size_bytes) -> Buffer;

/// Create a 2D depth buffer
auto createDepthTexture(SDL_GPUDevice* device, SDL_GPUTextureFormat format, std::uint32_t width,
                        std::uint32_t height) -> Texture;

/// Create a CPU-writable staging buffer for uploads to GPU buffers
auto createTransferBuffer(SDL_GPUDevice* device, std::size_t size_bytes) -> TransferBuffer;

/// Copy bytes into a transfer buffer, and record an upload from it into a GPU buffer
void upload(SDL_GPUDevice* device, SDL_GPUCommandBuffer* cmd, SDL_GPUTransferBuffer* transfer,
            SDL_GPUBuffer* buffer, std::span<const std::byte> bytes);

/// Fill a GPU buffer through a staging buffer of at most chunk_bytes, so that peak memory does not
/// grow with the buffer size. Blocks until the upload completes.
/// @param fill Called per chunk with the staging memory to write and its byte offset in the buffer
void uploadInChunks(SDL_GPUDevice* device, SDL_GPUBuffer* buffer, std::size_t size_bytes,
                    std::size_t chunk_bytes,
                    const std::function<void(std::span<std::byte>, std::size_t)>& fill);

}  // namespace grape::splat::gpu
