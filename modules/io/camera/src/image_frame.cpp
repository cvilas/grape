//=================================================================================================
// Copyright (C) 2025 GRAPE Contributors
//=================================================================================================

#include "grape/camera/image_frame.h"

#include <memory>
#include <string>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_pixels.h>
#include <SDL3/SDL_surface.h>

#include "frame_check.h"
#include "grape/log/syslog.h"

namespace grape::camera {

//-------------------------------------------------------------------------------------------------
auto save(const ImageFrame& frame, const std::filesystem::path& fname) -> bool {
  if (not isValid(frame)) {
    syslog::Warn("Failed to save snapshot: Invalid frame");
    return false;
  }
  const auto& header = frame.header;
  const auto sdl_frame = std::unique_ptr<SDL_Surface, void (*)(SDL_Surface*)>(
      SDL_CreateSurfaceFrom(static_cast<int>(header.image_spec.size.width),
                            static_cast<int>(header.image_spec.size.height),
                            static_cast<SDL_PixelFormat>(header.image_spec.pixel_format),
                            frame.pixels.data(), static_cast<int>(header.bytes_pitch)),
      SDL_DestroySurface);

  if (sdl_frame == nullptr) {
    syslog::Warn("Failed to create SDL surface: {}", SDL_GetError());
    return false;
  }
  if (not SDL_SaveBMP(sdl_frame.get(), fname.c_str())) {
    syslog::Warn("Failed to save snapshot: {}", SDL_GetError());
    return false;
  }
  syslog::Info("Saved snapshot to {}", fname.string());
  return true;
}
}  // namespace grape::camera
