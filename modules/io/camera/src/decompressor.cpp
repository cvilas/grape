//=================================================================================================
// Copyright (C) 2025 GRAPE Contributors
//=================================================================================================

#include "grape/camera/decompressor.h"

#include <cstring>
#include <utility>

#include <lz4.h>

#include "frame_check.h"
#include "grape/log/syslog.h"
#include "grape/wall_clock.h"

namespace grape::camera {

//-------------------------------------------------------------------------------------------------
Decompressor::Decompressor(Callback&& cb) : callback_(std::move(cb)) {
}

//-------------------------------------------------------------------------------------------------
auto Decompressor::decompress(std::span<const std::byte> bytes) -> bool {
  static constexpr auto HDR_SIZE = sizeof(ImageFrame::Header);
  if (bytes.size_bytes() < HDR_SIZE) [[unlikely]] {
    syslog::Error("Input data too small for header");
    return false;
  }

  ImageFrame image;
  std::memcpy(&image.header, bytes.data(), HDR_SIZE);

  // Limit memory use to what the received data can expand to
  static constexpr auto LZ4_MAX_COMPRESSION_RATIO = 255U;
  const auto compressed = bytes.subspan(HDR_SIZE);
  const auto data_size = pixelBytes(image.header);
  if ((image.header.timestamp < WallClock::TimePoint{}) or (data_size == 0U) or
      (data_size > LZ4_MAX_INPUT_SIZE) or
      (data_size > compressed.size() * LZ4_MAX_COMPRESSION_RATIO)) [[unlikely]] {
    syslog::Error("Invalid image header");
    return false;
  }
  if (buffer_.size() < data_size) {
    buffer_.resize(data_size);
  }

  // NOLINTBEGIN(cppcoreguidelines-pro-type-reinterpret-cast)
  const auto decompressed_data_size = LZ4_decompress_safe(
      reinterpret_cast<const char*>(compressed.data()), reinterpret_cast<char*>(buffer_.data()),
      static_cast<int>(compressed.size()), static_cast<int>(data_size));
  // NOLINTEND(cppcoreguidelines-pro-type-reinterpret-cast)
  if (std::cmp_not_equal(decompressed_data_size, data_size)) [[unlikely]] {
    syslog::Error("Failed to decompress image data");
    return false;
  }
  image.pixels = std::span{ buffer_.data(), data_size };

  callback_(image);

  return true;
}

}  // namespace grape::camera
