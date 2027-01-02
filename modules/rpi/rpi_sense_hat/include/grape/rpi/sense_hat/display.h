//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <cstdint>
#include <span>

namespace grape::rpi::sense_hat {

//=================================================================================================
/// Interface to the 8x8 RGB LED matrix in the Sense HAT v2
///
class Display {
public:
  struct Coordinate {
    std::uint8_t x;
    std::uint8_t y;
  };

  struct RGB888 {
    std::uint8_t r;
    std::uint8_t g;
    std::uint8_t b;
  };

  /// Red in the top 5 bits, green in the middle 6 bits, blue in the bottom 5 bits
  struct RGB565 {
    std::uint16_t value{};
    constexpr auto operator==(const RGB565&) const -> bool = default;
  };

  static constexpr auto WIDTH = 8U;
  static constexpr auto HEIGHT = 8U;
  static constexpr auto NUM_PIXELS = WIDTH * HEIGHT;

  static constexpr auto transform(const RGB888& color) -> RGB565 {
    // NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)
    return {
      .value = static_cast<std::uint16_t>(((color.r & 0xF8U) << 8U) | ((color.g & 0xFCU) << 3U) |
                                          ((color.b & 0xF8U) >> 3U)),
    };
    // NOLINTEND(cppcoreguidelines-avoid-magic-numbers)
  }

  Display();
  void clear();
  void set(const Coordinate& coord, const RGB565& color);
  void set(std::span<const RGB565, NUM_PIXELS> colors);

  ~Display();
  Display(const Display&) = delete;
  Display(Display&&) = delete;
  auto operator=(const Display&) = delete;
  auto operator=(Display&&) = delete;

private:
  std::span<RGB565, NUM_PIXELS> frame_buf_;
};

}  // namespace grape::rpi::sense_hat
