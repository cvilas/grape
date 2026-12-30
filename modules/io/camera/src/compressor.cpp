//=================================================================================================
// Copyright (C) 2025 GRAPE Contributors
//=================================================================================================

#include "grape/camera/compressor.h"

#include <cstring>   // for memcpy
#include <iterator>  // for next
#include <utility>   // for move

#include <lz4.h>

#include "frame_check.h"
#include "grape/camera/image_frame.h"
#include "grape/log/syslog.h"

namespace grape::camera {

//-------------------------------------------------------------------------------------------------
Compressor::Compressor(std::uint16_t speed, Callback&& cb)
  : speed_(speed), callback_(std::move(cb)) {
  syslog::Info("Compression speed set to {}", speed_);
}

//-------------------------------------------------------------------------------------------------
auto Compressor::compress(const ImageFrame& image) -> bool {
  static constexpr auto HDR_SIZE = sizeof(ImageFrame::Header);
  const auto data_size = pixelBytes(image.header);
  if ((not isValid(image)) or (data_size > LZ4_MAX_INPUT_SIZE)) [[unlikely]] {
    syslog::Error("Invalid image");
    return false;
  }

  const auto max_compressed_data_size = LZ4_compressBound(static_cast<int>(data_size));

  const auto max_dst_size = HDR_SIZE + static_cast<std::size_t>(max_compressed_data_size);
  if (buffer_.size() < max_dst_size) {
    buffer_.resize(max_dst_size);
  }

  std::memcpy(buffer_.data(), &image.header, HDR_SIZE);

  // NOLINTBEGIN(cppcoreguidelines-pro-type-reinterpret-cast)
  const auto compressed_data_size =
      LZ4_compress_fast(reinterpret_cast<const char*>(image.pixels.data()),
                        reinterpret_cast<char*>(std::next(buffer_.data(), HDR_SIZE)),
                        static_cast<int>(data_size), max_compressed_data_size, speed_);
  // NOLINTEND(cppcoreguidelines-pro-type-reinterpret-cast)
  if (compressed_data_size <= 0) {
    syslog::Error("Failed to compress image data");
    return false;
  }
  const auto src_size = data_size + HDR_SIZE;
  const auto dst_size = static_cast<std::size_t>(compressed_data_size) + HDR_SIZE;
  callback_({ buffer_.data(), dst_size }, { .src_size = src_size, .dst_size = dst_size });

  return true;
}

}  // namespace grape::camera
