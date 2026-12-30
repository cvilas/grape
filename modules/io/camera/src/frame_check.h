//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <cstddef>

#include <SDL3/SDL_pixels.h>

#include "grape/camera/image_frame.h"
#include "grape/camera/image_spec.h"

namespace grape::camera {

static_assert(PIXELFORMAT_NV12 == SDL_PIXELFORMAT_NV12);
static_assert(PIXELFORMAT_YV12 == SDL_PIXELFORMAT_YV12);
static_assert(PIXELFORMAT_YUY2 == SDL_PIXELFORMAT_YUY2);
static_assert(PIXELFORMAT_MJPG == SDL_PIXELFORMAT_MJPG);
static_assert(PIXELFORMAT_RGB24 == SDL_PIXELFORMAT_RGB24);

/// @return Size of the pixel data described by a header. 0 if the format is not supported or if the
/// pitch is too small for the image width
[[nodiscard]] constexpr auto pixelBytes(const ImageFrame::Header& header) -> std::size_t {
  // NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)
  const auto width = std::size_t{ header.image_spec.size.width };
  const auto height = std::size_t{ header.image_spec.size.height };
  const auto pitch = std::size_t{ header.bytes_pitch };
  const auto format = header.image_spec.pixel_format;
  const auto half = [](std::size_t n) { return (n + 1U) / 2U; };

  auto min_pitch = std::size_t{};
  auto chroma_bytes = std::size_t{};
  switch (format) {
    case SDL_PIXELFORMAT_MJPG:
      return pitch;
    case SDL_PIXELFORMAT_NV12:
    case SDL_PIXELFORMAT_NV21:
    case SDL_PIXELFORMAT_YV12:
    case SDL_PIXELFORMAT_IYUV:
      min_pitch = width;
      chroma_bytes = 2U * half(height) * half(pitch);
      break;
    case SDL_PIXELFORMAT_P010:
      min_pitch = 4U * half(width);
      chroma_bytes = 2U * half(height) * half(pitch);
      break;
    case SDL_PIXELFORMAT_YUY2:
    case SDL_PIXELFORMAT_UYVY:
    case SDL_PIXELFORMAT_YVYU:
      min_pitch = 4U * half(width);
      break;
    case SDL_PIXELFORMAT_RGB565:
    case SDL_PIXELFORMAT_XRGB1555:
    case SDL_PIXELFORMAT_RGBA5551:
      min_pitch = 2U * width;
      break;
    case SDL_PIXELFORMAT_RGB24:
    case SDL_PIXELFORMAT_BGR24:
      min_pitch = 3U * width;
      break;
    case SDL_PIXELFORMAT_XRGB8888:
    case SDL_PIXELFORMAT_RGBX8888:
    case SDL_PIXELFORMAT_XBGR8888:
    case SDL_PIXELFORMAT_BGRX8888:
    case SDL_PIXELFORMAT_ARGB8888:
    case SDL_PIXELFORMAT_RGBA8888:
    case SDL_PIXELFORMAT_ABGR8888:
    case SDL_PIXELFORMAT_BGRA8888:
    case SDL_PIXELFORMAT_ARGB2101010:
      min_pitch = 4U * width;
      break;
    default:
      break;
  }
  // NOLINTEND(cppcoreguidelines-avoid-magic-numbers)
  return ((min_pitch == 0U) or (pitch < min_pitch)) ? 0U : ((pitch * height) + chroma_bytes);
}

/// @return true if a frame holds all the pixel data described by its header
[[nodiscard]] constexpr auto isValid(const ImageFrame& frame) -> bool {
  const auto size = pixelBytes(frame.header);
  return (size != 0U) and (frame.pixels.size() >= size);
}

}  // namespace grape::camera
