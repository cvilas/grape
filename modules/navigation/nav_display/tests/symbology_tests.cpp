//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <string>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "drawing.h"
#include "grape/linalg/frames.h"
#include "grape/nav_interface/so3.h"
#include "grape/nav_interface/types.h"
#include "symbology.h"

namespace {

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,modernize-use-designated-initializers)

namespace nav_interface = grape::nav_interface;
using namespace grape::nav_display;

constexpr auto DEG = std::numbers::pi / 180.;

//-------------------------------------------------------------------------------------------------
/// @param euler Attitude (degrees)
auto makeEstimate(const nav_interface::EulerAngles& euler) -> nav_interface::Estimate {
  auto estimate = nav_interface::Estimate{};
  const auto attitude = decltype(estimate.attitude)::fromMatrix(nav_interface::fromEulerAngles(
      { .roll = euler.roll * DEG, .pitch = euler.pitch * DEG, .yaw = euler.yaw * DEG }));
  REQUIRE(attitude.has_value());
  estimate.attitude = attitude.value_or(estimate.attitude);
  return estimate;
}

//-------------------------------------------------------------------------------------------------
auto draw(const std::optional<nav_interface::Estimate>& estimate) -> Drawing {
  auto drawing = Drawing{};
  drawHud(drawing, estimate);
  return drawing;
}

//-------------------------------------------------------------------------------------------------
/// @return The horizon, from its left end to its right end when level: the longest line in the ball
auto horizon(const Drawing& drawing) -> Segment {
  static constexpr auto BALL_RADIUS = 256.;
  const auto length = [](const Segment& seg) -> double {
    const auto is_in_ball = (std::hypot(seg.from.x, seg.from.y) < BALL_RADIUS) &&
                            (std::hypot(seg.to.x, seg.to.y) < BALL_RADIUS);
    return is_in_ball ? std::hypot(seg.to.x - seg.from.x, seg.to.y - seg.from.y) : 0.;
  };
  const auto segments = drawing.segments();
  const auto longest = std::ranges::max_element(segments, {}, length);
  REQUIRE(longest != segments.end());
  return *longest;
}

//-------------------------------------------------------------------------------------------------
/// @return All text of a size, in drawing order
auto text(const Drawing& drawing, TextSize size) -> std::string {
  auto out = std::string{};
  for (const auto& glyph : drawing.glyphs()) {
    if (glyph.size == size) {
      out += glyph.character;
    }
  }
  return out;
}

//-------------------------------------------------------------------------------------------------
auto countWarnings(const Drawing& drawing) -> std::ptrdiff_t {
  return std::ranges::count(drawing.triangles(), WARNING_COLOR, &Triangle::color);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Horizon shows pitch and bank", "[nav_display]") {
  const auto raised = horizon(draw(makeEstimate({ .pitch = 10. })));
  CHECK(raised.from.y == Catch::Approx(100.));
  CHECK(raised.to.y == Catch::Approx(100.));

  const auto banked = horizon(draw(makeEstimate({ .roll = 30. })));
  CHECK(std::atan2(-banked.to.y, banked.to.x) == Catch::Approx(30. * DEG));

  // Sky and ground are both visible at any pitch
  for (const auto pitch : { -89., 89. }) {
    const auto line = horizon(draw(makeEstimate({ .pitch = pitch })));
    CAPTURE(pitch);
    CHECK(std::abs(line.to.y) < 240.);
    CHECK((line.to.y > 0.) == (pitch > 0.));
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Readouts show heading, speeds and altitude", "[nav_display]") {
  auto estimate = makeEstimate({ .yaw = -10. });
  estimate.velocity = grape::linalg::Vector3<nav_interface::Ned>{ 3., -4., -1.5 };
  estimate.position.altitude = 123.4;
  const auto drawing = draw(estimate);
  CHECK(text(drawing, TextSize::Medium) == "350"
                                           "5.0"
                                           "123.4");
  CHECK(text(drawing, TextSize::Small).contains("VS +1.5 M/S"));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Symbols fit in the display in any state", "[nav_display]") {
  const auto check_fits = [](const std::optional<nav_interface::Estimate>& estimate) {
    const auto check_point = [](Point point) {
      REQUIRE(std::abs(point.x) <= HUD_WIDTH / 2.);
      REQUIRE(std::abs(point.y) <= HUD_HEIGHT / 2.);
    };
    const auto drawing = draw(estimate);
    for (const auto& segment : drawing.segments()) {
      check_point(segment.from);
      check_point(segment.to);
    }
    for (const auto& glyph : drawing.glyphs()) {
      const auto reach = textHeight(glyph.size) / 2.;
      check_point({ glyph.centre.x - reach, glyph.centre.y - reach });
      check_point({ glyph.centre.x + reach, glyph.centre.y + reach });
    }
    for (const auto& triangle : drawing.triangles()) {
      std::ranges::for_each(triangle.corners, check_point);
    }
  };
  // Heading has an instrument of its own, so it need not be combined with every roll and pitch
  for (auto roll = -180; roll <= 180; roll += 30) {
    for (auto pitch = -90; pitch <= 90; pitch += 15) {
      check_fits(
          makeEstimate({ .roll = 1. * roll, .pitch = 1. * pitch, .yaw = 1. * (roll + pitch) }));
    }
  }
  check_fits(std::nullopt);
  auto fast = makeEstimate({});
  fast.velocity = grape::linalg::Vector3<nav_interface::Ned>{ 300., 0., -100. };
  fast.position.altitude = 12'000.;
  check_fits(fast);
  fast.velocity = grape::linalg::Vector3<nav_interface::Ned>{ 0., 0., 100. };
  fast.position.altitude = -400.;
  check_fits(fast);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Without an estimate, every instrument has a red flag and no value", "[nav_display]") {
  static constexpr auto NUM_INSTRUMENTS = 5;
  static constexpr auto TRIANGLES_PER_FLAG = 2;
  const auto blank = draw(std::nullopt);
  CHECK(countWarnings(blank) == NUM_INSTRUMENTS * TRIANGLES_PER_FLAG);
  CHECK(std::ranges::none_of(
      blank.glyphs(), [](char character) { return (character >= '0') && (character <= '9'); },
      &Glyph::character));
  CHECK(countWarnings(draw(makeEstimate({}))) == 0);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,modernize-use-designated-initializers)

}  // namespace
