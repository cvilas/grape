//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#include <cstddef>
#include <numbers>
#include <set>

#include <catch2/catch_test_macros.hpp>

#include "compass.h"
#include "grape/nav_interface/so3.h"
#include "grape/nav_interface/types.h"

namespace {

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

namespace nav_interface = grape::nav_interface;
using namespace grape::rpi::sense_hat;

constexpr auto DEG = std::numbers::pi / 180.;

//-------------------------------------------------------------------------------------------------
/// @param euler Attitude (degrees)
auto draw(const nav_interface::EulerAngles& euler, double heading_std = 1.) -> Frame {
  auto estimate = nav_interface::Estimate{};
  const auto attitude = decltype(estimate.attitude)::fromMatrix(nav_interface::fromEulerAngles(
      { .roll = euler.roll * DEG, .pitch = euler.pitch * DEG, .yaw = euler.yaw * DEG }));
  REQUIRE(attitude.has_value());
  estimate.attitude = attitude.value_or(estimate.attitude);
  estimate.attitude_std = grape::linalg::Vector3<nav_interface::Ned>{ 0., 0., heading_std * DEG };
  return drawCompass(estimate);
}

//-------------------------------------------------------------------------------------------------
/// @return Indices (row * 8 + column) of the lit pixels, on the outer ring or inside it
auto litPixels(const Frame& frame, bool on_ring) -> std::set<std::size_t> {
  auto lit = std::set<std::size_t>{};
  for (auto i = 0UZ; i < frame.size(); ++i) {
    const auto col = i % 8UZ;
    const auto row = i / 8UZ;
    const auto is_ring = (col == 0UZ) || (col == 7UZ) || (row == 0UZ) || (row == 7UZ);
    if ((is_ring == on_ring) && (frame.at(i).value != 0U)) {
      lit.insert(i);
    }
  }
  return lit;
}

using Pixels = std::set<std::size_t>;

//-------------------------------------------------------------------------------------------------
TEST_CASE("Compass dot points north", "[sense_hat]") {
  CHECK(litPixels(draw({ .yaw = 0. }), true) == Pixels{ 31, 39 });    // ahead
  CHECK(litPixels(draw({ .yaw = 90. }), true) == Pixels{ 3, 4 });     // left
  CHECK(litPixels(draw({ .yaw = 180. }), true) == Pixels{ 24, 32 });  // behind
  CHECK(litPixels(draw({ .yaw = -90. }), true) == Pixels{ 59, 60 });  // right
  CHECK(litPixels(draw({ .yaw = 45. }), true) == Pixels{ 7 });        // ahead and left
  CHECK(litPixels(draw({ .pitch = 30., .yaw = 90. }), true) == Pixels{ 3, 4 });
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Compass dot is one or two pixels at any heading", "[sense_hat]") {
  for (auto yaw = 0; yaw < 360; ++yaw) {
    const auto lit = litPixels(draw({ .yaw = static_cast<double>(yaw) }), true).size();
    CHECK(((lit == 1UZ) || (lit == 2UZ)));
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Compass dot changes color when heading is uncertain", "[sense_hat]") {
  CHECK(draw({ .yaw = 45. }, 1.).at(7) == Display::transform({ .r = 255, .g = 0, .b = 0 }));
  CHECK(draw({ .yaw = 45. }, 20.).at(7) == Display::transform({ .r = 255, .g = 140, .b = 0 }));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Bubble moves to the high side", "[sense_hat]") {
  const auto level = draw({});
  CHECK(litPixels(level, false) == Pixels{ 27, 28, 35, 36 });
  CHECK(litPixels(draw({ .pitch = 5. }), false) == Pixels{ 28, 29, 36, 37 });    // ahead
  CHECK(litPixels(draw({ .roll = 5. }), false) == Pixels{ 19, 20, 27, 28 });     // left
  CHECK(litPixels(draw({ .pitch = -60. }), false) == Pixels{ 25, 26, 33, 34 });  // stays in the
                                                                                 // ring
  CHECK(level.at(27) != draw({ .pitch = 5. }).at(28));  // color tells level from tilted
  CHECK(litPixels(draw({ .roll = 180. }), false).empty());
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
