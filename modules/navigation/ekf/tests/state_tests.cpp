//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <cmath>
#include <numbers>

#include "catch2/catch_approx.hpp"
#include "catch2/catch_test_macros.hpp"
#include "grape/ekf/geodesy.h"
#include "grape/ekf/state.h"
#include "test_helpers.h"

namespace {

using Catch::Approx;
using grape::ekf::Vec3;
using grape::ekf::test::checkNear;
namespace ekf = grape::ekf;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

//-------------------------------------------------------------------------------------------------
TEST_CASE("WGS-84 normal gravity and radii match published values", "[ekf][geodesy]") {
  // NIMA TR8350.2: γ_e = 9.7803253359, γ_p = 9.8321849378
  CHECK(ekf::normalGravity(0., 0.) == Approx(9.7803253359).epsilon(1e-10));
  CHECK(ekf::normalGravity(std::numbers::pi / 2., 0.) == Approx(9.8321849378).epsilon(1e-9));
  CHECK(ekf::normalGravity(0., 1000.) < ekf::normalGravity(0., 0.));
  const auto equator = ekf::radiiOfCurvature(0.);
  CHECK(equator.transverse == Approx(6378137.));
  CHECK(equator.meridian == Approx(6335439.327));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Earth and transport rates turn the right way", "[ekf][geodesy]") {
  // At the equator, Earth rate is horizontal, pointing north
  checkNear(ekf::earthRate(0.), Vec3{ 7.292115e-5, 0., 0. }, 1e-15);
  // At 45° north it has equal north and up (negative down) components
  const auto rate = ekf::earthRate(std::numbers::pi / 4.);
  CHECK(rate(0) == Approx(-rate(2)));

  // Going north tips NED backwards, about west: one turn per circumference of the Earth
  const auto northwards = ekf::transportRate({}, Vec3{ 10., 0., 0. });
  checkNear(northwards, Vec3{ 0., -10. / 6335439.327, 0. }, 1e-15);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("displace and displacementNed are inverses", "[ekf][geodesy]") {
  const auto origin =
      ekf::Geodetic{ .latitude = 0.9, .longitude = std::numbers::pi - 1e-6, .altitude = 50. };
  const auto shift = Vec3{ 120., 80., 15. };
  const auto moved = ekf::displace(origin, shift);
  checkNear(ekf::displacementNed(origin, moved), shift, 1e-6);
  // Longitude wraps across the antimeridian
  CHECK(moved.longitude < 0.);
  CHECK(moved.altitude == Approx(35.));
  // The same angle spans more metres higher up
  const auto high =
      ekf::displacementNed({ .altitude = 1000. }, { .latitude = 1e-3, .altitude = 1000. });
  CHECK(high(0) == Approx((6335439.327 + 1000.) * 1e-3).epsilon(1e-9));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("difference inverts inject", "[ekf][state]") {
  const auto state = ekf::test::typicalState();
  auto error = ekf::StateVector{};
  for (auto i = 0UZ; i < ekf::state::SIZE; ++i) {
    error(i) = 0.1 * std::sin(1. + static_cast<double>(i));  // different for each
  }
  checkNear(ekf::difference(ekf::inject(state, error), state), error, 1e-9);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Attitude error is applied on the left, in NED", "[ekf][state]") {
  // A heading error is a rotation about NED down, whatever the vehicle's attitude
  const auto state = ekf::test::typicalState();
  auto error = ekf::StateVector{};
  error(ekf::state::HEADING) = 0.1;
  const auto corrected = ekf::rotation(ekf::inject(state, error));
  const auto expected = ekf::expMatrix(Vec3{ 0., 0., 0.1 }) * ekf::rotation(state);
  checkNear(corrected, expected, 1e-12);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
