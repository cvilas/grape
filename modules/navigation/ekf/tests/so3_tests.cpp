//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <cmath>
#include <numbers>
#include <random>

#include "catch2/catch_approx.hpp"
#include "catch2/catch_test_macros.hpp"
#include "grape/ekf/geodesy.h"
#include "grape/ekf/so3.h"
#include "grape/ekf/state.h"
#include "test_helpers.h"

namespace {

using Catch::Approx;
using grape::ekf::Vec3;
using grape::ekf::test::checkNear;
using grape::ekf::test::randomVector;
namespace ekf = grape::ekf;
namespace linalg = grape::linalg;

// Fixed seeds keep the tests reproducible
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,cert-msc32-c,cert-msc51-cpp,bugprone-random-generator-seed)

//-------------------------------------------------------------------------------------------------
TEST_CASE("skew(a) b equals a x b", "[ekf][so3]") {
  const auto lhs = Vec3{ 1., -2., 3. };
  const auto rhs = Vec3{ 0.5, 4., -1. };
  checkNear(ekf::skew(lhs) * rhs, linalg::cross(lhs, rhs), 1e-15);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Exp maps a rotation vector to the rotation about it", "[ekf][so3]") {
  // A quarter turn about down takes north to east
  const auto rot = ekf::expMatrix(Vec3{ 0., 0., std::numbers::pi / 2. });
  checkNear(rot * Vec3{ 1., 0., 0. }, Vec3{ 0., 1., 0. }, 1e-15);
  // The rotation axis is unchanged
  const auto axis = Vec3{ 1., 2., -2. } / 3.;
  checkNear(ekf::expMatrix(axis * 0.7) * axis, axis, 1e-15);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Matrix and quaternion exponentials agree", "[ekf][so3]") {
  auto rng = std::mt19937_64{ 42 };
  for (const auto scale : { 1e-9, 1e-4, 0.5, 3. }) {
    const auto theta = randomVector(rng, scale);
    INFO("theta scale " << scale);
    const auto rot = ekf::expMatrix(theta);
    checkNear(linalg::rotationMatrix(ekf::expQuaternion(theta)), rot, 1e-12);
    checkNear(rot * linalg::transpose(rot), linalg::identity<3>(), 1e-12);
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Log inverts Exp", "[ekf][so3]") {
  auto rng = std::mt19937_64{ 7 };
  for (const auto scale : { 0., 1e-9, 1e-3, 1., 1.8 }) {
    const auto theta = randomVector(rng, scale);
    INFO("theta scale " << scale);
    const auto quat = ekf::expQuaternion(theta);
    checkNear(ekf::logQuaternion(quat), theta, 1e-12);
    // q and -q are the same rotation
    const auto negated = ekf::Quat{ .x = -quat.x, .y = -quat.y, .z = -quat.z, .w = -quat.w };
    checkNear(ekf::logQuaternion(negated), theta, 1e-12);
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Quaternion product composes rotation matrices", "[ekf][so3]") {
  // The estimator relies on C(p q) = C(p) C(q)
  const auto lhs = ekf::expQuaternion(Vec3{ 0.3, -0.1, 0.8 });
  const auto rhs = ekf::expQuaternion(Vec3{ -0.5, 0.4, 0.2 });
  checkNear(linalg::rotationMatrix(lhs * rhs),
            linalg::rotationMatrix(lhs) * linalg::rotationMatrix(rhs), 1e-12);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Euler angles round trip", "[ekf][so3]") {
  const auto angles = ekf::EulerAngles{ .roll = 0.3, .pitch = -0.4, .yaw = 2.5 };
  const auto back = ekf::eulerAngles(ekf::fromEulerAngles(angles));
  CHECK(back.roll == Approx(angles.roll));
  CHECK(back.pitch == Approx(angles.pitch));
  CHECK(back.yaw == Approx(angles.yaw));
  // Body forward is along the heading when level
  const auto level = ekf::fromEulerAngles({ .roll = 0., .pitch = 0., .yaw = 0.5 });
  checkNear(level * Vec3{ 1., 0., 0. }, Vec3{ std::cos(0.5), std::sin(0.5), 0. }, 1e-15);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("wrapPi wraps to the principal interval", "[ekf][so3]") {
  CHECK(ekf::wrapPi(0.1) == Approx(0.1));
  CHECK(ekf::wrapPi((2. * std::numbers::pi) + 0.1) == Approx(0.1));
  CHECK(ekf::wrapPi((-2. * std::numbers::pi) - 0.1) == Approx(-0.1));
  CHECK(std::fabs(ekf::wrapPi(3. * std::numbers::pi)) == Approx(std::numbers::pi));
}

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
TEST_CASE("Earth rate points along the spin axis", "[ekf][geodesy]") {
  // At the equator, Earth rate is horizontal, pointing north
  checkNear(ekf::earthRate(0.), Vec3{ 7.292115e-5, 0., 0. }, 1e-15);
  // At 45° north it has equal north and up (negative down) components
  const auto rate = ekf::earthRate(std::numbers::pi / 4.);
  CHECK(rate(0) == Approx(-rate(2)));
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
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("ISA pressure altitude", "[ekf][geodesy]") {
  CHECK(ekf::pressureAltitude(101325.) == Approx(0.).margin(1e-9));
  // ISA: 1000 m at 89874.6 Pa
  CHECK(ekf::pressureAltitude(89874.6) == Approx(1000.).margin(0.5));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("difference inverts inject", "[ekf][state]") {
  const auto state = ekf::test::typicalState();
  auto rng = std::mt19937_64{ 3 };
  auto error = ekf::StateVector{};
  for (auto i = 0UZ; i < ekf::state::SIZE; ++i) {
    error(i) = std::uniform_real_distribution<double>{ -0.1, 0.1 }(rng);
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

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,cert-msc32-c,cert-msc51-cpp,bugprone-random-generator-seed)

}  // namespace
