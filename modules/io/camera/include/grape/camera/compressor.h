//=================================================================================================
// Copyright (C) 2025 GRAPE Contributors
//=================================================================================================

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace grape::camera {

struct ImageFrame;

//=================================================================================================
/// Compresses an image frame without loss into byte stream for network transmission
class Compressor {
public:
  struct Stats {
    std::size_t src_size;
    std::size_t dst_size;
  };
  using Callback = std::function<void(std::span<const std::byte>, const Stats&)>;

  /// Constructor
  /// @param cb callback to trigger when compressed image is available
  /// @param speed compression speed. range=[1 (slow, max comp.), 65535 (fast, min comp.)]
  Compressor(std::uint16_t speed, Callback&& cb);

  /// Compress an image and trigger callback when done
  /// @param image Source image to compress
  /// @return true on success, false if the image is invalid or too large
  [[nodiscard]] auto compress(const ImageFrame& image) -> bool;

private:
  std::uint16_t speed_{ 1 };
  std::vector<std::byte> buffer_;  //!< compressed data buffer
  Callback callback_;
};
}  // namespace grape::camera
