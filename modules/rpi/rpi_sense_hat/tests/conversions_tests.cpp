//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#include <array>
#include <numbers>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "conversions.h"

namespace {

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

using namespace grape::rpi::sense_hat;

//-------------------------------------------------------------------------------------------------
void checkEqual(const BodyVector& vec, const std::array<double, 3>& expected) {
  for (auto i = 0UZ; i < expected.size(); ++i) {
    CHECK(vec.coordinates()(i) == Catch::Approx(expected.at(i)));
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Raw counts convert to SI units in the body frame", "[sense_hat]") {
  static constexpr auto RAW = Counts{ .x = 1000, .y = 2000, .z = 3000 };
  static constexpr auto RAD = std::numbers::pi / 180.;
  checkEqual(angularRate(RAW), { 70. * RAD, 140. * RAD, -210. * RAD });
  checkEqual(specificForce(RAW), { 0.732 * 9.80665, 1.464 * 9.80665, -2.196 * 9.80665 });
  checkEqual(magneticField(RAW), { -14e-6, 28e-6, -42e-6 });
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
