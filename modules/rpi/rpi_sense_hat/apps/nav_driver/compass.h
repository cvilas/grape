//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>

#include "grape/nav_interface/so3.h"
#include "grape/nav_interface/types.h"
#include "grape/rpi/sense_hat/display.h"

//=================================================================================================
// Draws an attitude estimate as a compass with a bubble level:
// - A dot on the outer ring of pixels points north. It is red, or amber if heading is uncertain.
// - A 2x2 bubble inside the ring moves towards the high side of the board. It is white, or green
//   when centred: the board is level. It is hidden if the board is upside down.
//
// Seen from above the LEDs, display columns count forward and rows count right, in the body frame
// of grape/nav_interface/types.h.
//=================================================================================================

namespace grape::rpi::sense_hat {

using Frame = std::array<Display::RGB565, Display::NUM_PIXELS>;

/// Position on the display, in pixels. Whole numbers are pixel centres.
struct DisplayPoint {
  double col;
  double row;
};

/// Distance from the centre of the display to the centres of the outer pixels
constexpr auto RING_RADIUS = (Display::WIDTH - 1U) / 2.;

//-------------------------------------------------------------------------------------------------
/// @return Where the direction of north, projected on the board, crosses the outer ring of pixels
inline auto northDot(const nav_interface::Mat3& c_nb) -> DisplayPoint {
  // North in body axes is the first row of C_nb
  const auto forward = c_nb(0, 0);
  const auto right = c_nb(0, 1);
  // Zero if the board faces north or south edge-on, where the projection vanishes
  static constexpr auto MIN_LENGTH = 1e-6;
  const auto length = std::max({ std::abs(forward), std::abs(right), MIN_LENGTH });
  // Quarter-pixel steps: finer ones would redraw the display for changes too small to see
  static constexpr auto STEPS = 4.;
  const auto place = [length](double component) -> double {
    return RING_RADIUS + (std::round(STEPS * RING_RADIUS * component / length) / STEPS);
  };
  return { .col = place(forward), .row = place(right) };
}

//-------------------------------------------------------------------------------------------------
/// @return Centre of the bubble, which moves in whole pixels
inline auto bubble(const nav_interface::Mat3& c_nb) -> DisplayPoint {
  static constexpr auto TILT_PER_PIXEL = 5. * std::numbers::pi / 180.;
  static constexpr auto MAX_TRAVEL = 2.;  // stays inside the ring
  const auto place = [](double up) -> double {
    return RING_RADIUS + std::clamp(std::round(std::asin(std::clamp(up, -1., 1.)) / TILT_PER_PIXEL),
                                    -MAX_TRAVEL, MAX_TRAVEL);
  };
  // Down in body axes is the third row of C_nb
  return { .col = place(-c_nb(2, 0)), .row = place(-c_nb(2, 1)) };
}

//-------------------------------------------------------------------------------------------------
/// @return Display contents for an estimate
inline auto drawCompass(const nav_interface::Estimate& estimate) -> Frame {
  static constexpr auto RED = Display::RGB888{ .r = 255, .g = 0, .b = 0 };
  static constexpr auto AMBER = Display::RGB888{ .r = 255, .g = 140, .b = 0 };
  static constexpr auto GREEN = Display::transform({ .r = 0, .g = 160, .b = 0 });
  static constexpr auto WHITE = Display::transform({ .r = 130, .g = 130, .b = 130 });
  static constexpr auto MAX_HEADING_STD = 10. * std::numbers::pi / 180.;

  const auto& c_nb = estimate.attitude.matrix();
  const auto north = northDot(c_nb);
  const auto north_color = (estimate.attitude_std.coordinates()(2) < MAX_HEADING_STD) ? RED : AMBER;
  const auto level = bubble(c_nb);
  static constexpr auto HALF_PIXEL = 0.5;
  const auto is_centred = (std::abs(level.col - RING_RADIUS) < HALF_PIXEL) &&
                          (std::abs(level.row - RING_RADIUS) < HALF_PIXEL);
  const auto is_upright = c_nb(2, 2) > 0.;

  auto frame = Frame{};
  for (auto i = 0UZ; i < frame.size(); ++i) {
    const auto row_index = i / Display::WIDTH;
    const auto col = static_cast<double>(i % Display::WIDTH);
    const auto row = static_cast<double>(row_index);
    // The dot is shared between the pixels it overlaps
    const auto share =
        std::max(0., 1. - std::abs(col - north.col)) * std::max(0., 1. - std::abs(row - north.row));
    const auto dim = [share](std::uint8_t value) -> std::uint8_t {
      return static_cast<std::uint8_t>(share * value);
    };
    if (share > 0.) {
      frame.at(i) = Display::transform(
          { .r = dim(north_color.r), .g = dim(north_color.g), .b = dim(north_color.b) });
    } else if (is_upright && (std::abs(col - level.col) < 1.) && (std::abs(row - level.row) < 1.)) {
      frame.at(i) = is_centred ? GREEN : WHITE;
    }
  }
  return frame;
}

}  // namespace grape::rpi::sense_hat
