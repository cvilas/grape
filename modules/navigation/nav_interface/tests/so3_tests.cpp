//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <cmath>
#include <cstddef>
#include <numbers>

#include "catch2/catch_approx.hpp"
#include "catch2/catch_test_macros.hpp"
#include "grape/nav_interface/so3.h"

namespace {

using Catch::Approx;
using grape::nav_interface::Vec3;
namespace nav_interface = grape::nav_interface;
namespace linalg = grape::linalg;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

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
TEST_CASE("Exp maps a rotation vector to the rotation about it", "[nav_interface][so3]") {
  // A quarter turn about down takes north to east
  const auto rot = nav_interface::expMatrix(Vec3{ 0., 0., std::numbers::pi / 2. });
  checkNear(rot * Vec3{ 1., 0., 0. }, Vec3{ 0., 1., 0. }, 1e-15);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Quaternion Exp agrees with matrix Exp, and Log inverts it", "[nav_interface][so3]") {
  for (const auto angle : { 0., 1e-9, 1e-3, 3. }) {
    INFO("angle " << angle);
    const auto theta = Vec3{ 2., -3., 6. } * (angle / 7.);
    const auto quat = nav_interface::expQuaternion(theta);
    checkNear(linalg::rotationMatrix(quat), nav_interface::expMatrix(theta), 1e-12);
    checkNear(nav_interface::logQuaternion(quat), theta, 1e-12);
    // q and -q are the same rotation
    const auto negated =
        nav_interface::Quat{ .x = -quat.x, .y = -quat.y, .z = -quat.z, .w = -quat.w };
    checkNear(nav_interface::logQuaternion(negated), theta, 1e-12);
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Euler angles round trip", "[nav_interface][so3]") {
  const auto angles = nav_interface::EulerAngles{ .roll = 0.3, .pitch = 0.4, .yaw = 2.5 };
  const auto c_nb = nav_interface::fromEulerAngles(angles);
  const auto back = nav_interface::eulerAngles(c_nb);
  CHECK(back.roll == Approx(angles.roll));
  CHECK(back.pitch == Approx(angles.pitch));
  CHECK(back.yaw == Approx(angles.yaw));
  // Forward is along the heading, and up with the nose. Right is down when banked right.
  checkNear(c_nb * Vec3{ 1., 0., 0. },
            Vec3{ std::cos(0.4) * std::cos(2.5), std::cos(0.4) * std::sin(2.5), -std::sin(0.4) },
            1e-15);
  CHECK((c_nb * Vec3{ 0., 1., 0. })(2) > 0.);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("wrapPi wraps to the principal interval", "[nav_interface][so3]") {
  CHECK(nav_interface::wrapPi((2. * std::numbers::pi) + 0.1) == Approx(0.1));
  CHECK(nav_interface::wrapPi((-2. * std::numbers::pi) - 0.1) == Approx(-0.1));
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
