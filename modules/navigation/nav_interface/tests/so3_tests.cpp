//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <cmath>
#include <cstddef>
#include <numbers>
#include <random>

#include "catch2/catch_approx.hpp"
#include "catch2/catch_test_macros.hpp"
#include "grape/nav_interface/so3.h"

namespace {

using Catch::Approx;
using grape::nav_interface::Vec3;
namespace nav_interface = grape::nav_interface;
namespace linalg = grape::linalg;

// Fixed seeds keep the tests reproducible
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,cert-msc32-c,cert-msc51-cpp,bugprone-random-generator-seed)

//-------------------------------------------------------------------------------------------------
template <std::size_t R, std::size_t C>
void checkNear(const linalg::Matrix<R, C>& actual, const linalg::Matrix<R, C>& expected,
               double tol) {
  for (auto row = 0UZ; row < R; ++row) {
    for (auto col = 0UZ; col < C; ++col) {
      INFO("element (" << row << ", " << col << ")");
      CHECK(std::fabs(actual(row, col) - expected(row, col)) <= tol);
    }
  }
}

//-------------------------------------------------------------------------------------------------
auto randomVector(std::mt19937_64& rng, double scale) -> Vec3 {
  auto dist = std::uniform_real_distribution<double>{ -scale, scale };
  return Vec3{ dist(rng), dist(rng), dist(rng) };
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("skew(a) b equals a x b", "[nav_interface][so3]") {
  const auto lhs = Vec3{ 1., -2., 3. };
  const auto rhs = Vec3{ 0.5, 4., -1. };
  checkNear(nav_interface::skew(lhs) * rhs, linalg::cross(lhs, rhs), 1e-15);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Exp maps a rotation vector to the rotation about it", "[nav_interface][so3]") {
  // A quarter turn about down takes north to east
  const auto rot = nav_interface::expMatrix(Vec3{ 0., 0., std::numbers::pi / 2. });
  checkNear(rot * Vec3{ 1., 0., 0. }, Vec3{ 0., 1., 0. }, 1e-15);
  // The rotation axis is unchanged
  const auto axis = Vec3{ 1., 2., -2. } / 3.;
  checkNear(nav_interface::expMatrix(axis * 0.7) * axis, axis, 1e-15);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Matrix and quaternion exponentials agree", "[nav_interface][so3]") {
  auto rng = std::mt19937_64{ 42 };
  for (const auto scale : { 1e-9, 1e-4, 0.5, 3. }) {
    const auto theta = randomVector(rng, scale);
    INFO("theta scale " << scale);
    const auto rot = nav_interface::expMatrix(theta);
    checkNear(linalg::rotationMatrix(nav_interface::expQuaternion(theta)), rot, 1e-12);
    checkNear(rot * linalg::transpose(rot), linalg::identity<3>(), 1e-12);
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Log inverts Exp", "[nav_interface][so3]") {
  auto rng = std::mt19937_64{ 7 };
  for (const auto scale : { 0., 1e-9, 1e-3, 1., 1.8 }) {
    const auto theta = randomVector(rng, scale);
    INFO("theta scale " << scale);
    const auto quat = nav_interface::expQuaternion(theta);
    checkNear(nav_interface::logQuaternion(quat), theta, 1e-12);
    // q and -q are the same rotation
    const auto negated =
        nav_interface::Quat{ .x = -quat.x, .y = -quat.y, .z = -quat.z, .w = -quat.w };
    checkNear(nav_interface::logQuaternion(negated), theta, 1e-12);
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Quaternion product composes rotation matrices", "[nav_interface][so3]") {
  // The estimator relies on C(p q) = C(p) C(q)
  const auto lhs = nav_interface::expQuaternion(Vec3{ 0.3, -0.1, 0.8 });
  const auto rhs = nav_interface::expQuaternion(Vec3{ -0.5, 0.4, 0.2 });
  checkNear(linalg::rotationMatrix(lhs * rhs),
            linalg::rotationMatrix(lhs) * linalg::rotationMatrix(rhs), 1e-12);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Euler angles round trip", "[nav_interface][so3]") {
  const auto angles = nav_interface::EulerAngles{ .roll = 0.3, .pitch = -0.4, .yaw = 2.5 };
  const auto back = nav_interface::eulerAngles(nav_interface::fromEulerAngles(angles));
  CHECK(back.roll == Approx(angles.roll));
  CHECK(back.pitch == Approx(angles.pitch));
  CHECK(back.yaw == Approx(angles.yaw));
  // Body forward is along the heading when level
  const auto level = nav_interface::fromEulerAngles({ .roll = 0., .pitch = 0., .yaw = 0.5 });
  checkNear(level * Vec3{ 1., 0., 0. }, Vec3{ std::cos(0.5), std::sin(0.5), 0. }, 1e-15);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("wrapPi wraps to the principal interval", "[nav_interface][so3]") {
  CHECK(nav_interface::wrapPi(0.1) == Approx(0.1));
  CHECK(nav_interface::wrapPi((2. * std::numbers::pi) + 0.1) == Approx(0.1));
  CHECK(nav_interface::wrapPi((-2. * std::numbers::pi) - 0.1) == Approx(-0.1));
  CHECK(std::fabs(nav_interface::wrapPi(3. * std::numbers::pi)) == Approx(std::numbers::pi));
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,cert-msc32-c,cert-msc51-cpp,bugprone-random-generator-seed)

}  // namespace
