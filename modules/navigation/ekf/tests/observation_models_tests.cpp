//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <array>
#include <cmath>

#include "catch2/catch_approx.hpp"
#include "catch2/catch_test_macros.hpp"
#include "grape/ekf/geodesy.h"
#include "grape/ekf/observation_models.h"
#include "test_helpers.h"

namespace {

using Catch::Approx;
using grape::ekf::NominalState;
using grape::ekf::Vec3;
namespace ekf = grape::ekf;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

constexpr auto LEVER_ARM = Vec3{ 0.3, -0.2, -0.4 };
constexpr auto BASELINE = Vec3{ 0.2, 1.1, 0.1 };
constexpr auto VARIANCE = 1.;

//-------------------------------------------------------------------------------------------------
/// Checks each observation's Jacobian against central differences of its innovation:
/// H = ∂h/∂δx = -∂y/∂δx, with y = z - h(x ⊞ δx)
template <typename Model>
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void checkJacobian(const NominalState& state, Model model, double eps, double tol) {
  const auto nominal = model(state);
  for (auto col = 0UZ; col < ekf::state::SIZE; ++col) {
    auto error = ekf::StateVector{};
    error(col) = eps;
    const auto plus = model(ekf::inject(state, error));
    const auto minus = model(ekf::inject(state, error * -1.));
    for (auto row = 0UZ; row < nominal.size(); ++row) {
      const auto numeric =
          -ekf::wrapPi(plus.at(row).innovation - minus.at(row).innovation) / (2. * eps);
      INFO("observation " << row << ", state " << col);
      CHECK(nominal.at(row).jacobian(col) == Approx(numeric).epsilon(0.).margin(tol));
    }
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("GNSS position model", "[ekf][observation_models]") {
  const auto state = ekf::test::typicalState();
  // The antenna sits at the IMU plus the lever arm, rotated into NED
  const auto antenna = ekf::displace(state.position, ekf::rotation(state) * LEVER_ARM);
  const auto at_truth = ekf::horizontalPosition(state, antenna, LEVER_ARM, VARIANCE);
  CHECK(at_truth.at(0).innovation == Approx(0.).margin(1e-9));
  CHECK(at_truth.at(1).innovation == Approx(0.).margin(1e-9));

  const auto measured = ekf::displace(antenna, Vec3{ 3., -2., 0. });
  checkJacobian(
      state,
      [&](const NominalState& st) {
        return ekf::horizontalPosition(st, measured, LEVER_ARM, VARIANCE);
      },
      1e-3, 1e-6);  // ε large: geodetic latitude resolves only ~1 nm
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("GNSS velocity model", "[ekf][observation_models]") {
  const auto state = ekf::test::typicalState();
  const auto gyro = Vec3{ 0.3, -0.5, 0.8 };  // measured rate, before bias correction
  const auto measured = Vec3{ 11., -4., 2. };
  checkJacobian(
      state,
      [&](const NominalState& st) {
        return ekf::gnssVelocity(st, measured, LEVER_ARM, gyro - st.gyro_bias, VARIANCE);
      },
      1e-6, 1e-7);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Altitude model", "[ekf][observation_models]") {
  const auto state = ekf::test::typicalState();
  // A sensor 1 m above the IMU of a level vehicle reads 1 m higher than the IMU altitude
  auto level = NominalState{};
  level.position = state.position;
  const auto above = Vec3{ 0., 0., -1. };
  CHECK(ekf::altitude(level, state.position.altitude + 1., above, VARIANCE).innovation ==
        Approx(0.).margin(1e-12));
  checkJacobian(
      state,
      [&](const NominalState& st) {
        return std::array{ ekf::altitude(st, 100., LEVER_ARM, VARIANCE) };
      },
      1e-6, 1e-7);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Dual-antenna heading model", "[ekf][observation_models]") {
  // With a level vehicle and the baseline along body forward, the measurement is the yaw
  auto level = NominalState{};
  level.attitude =
      ekf::Quat::fromMatrix(ekf::fromEulerAngles({ .roll = 0., .pitch = 0., .yaw = 0.7 }));
  const auto forward = ekf::gnssHeading(level, 0.7, Vec3{ 1., 0., 0. }, VARIANCE);
  REQUIRE(forward.has_value());
  CHECK(forward.value().innovation ==  // NOLINT(bugprone-unchecked-optional-access)
        Approx(0.).margin(1e-12));

  const auto state = ekf::test::typicalState();
  checkJacobian(
      state,
      [&](const NominalState& st) {
        return std::array{ ekf::gnssHeading(st, 1., BASELINE, VARIANCE).value() };
      },
      1e-6, 1e-7);

  // A vertical baseline has no azimuth
  CHECK_FALSE(ekf::gnssHeading(level, 0., Vec3{ 0., 0., 1. }, VARIANCE).has_value());
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Magnetometer model", "[ekf][observation_models]") {
  const auto state = ekf::test::typicalState();
  const auto measured = Vec3{ 2e-5, 1e-5, 4e-5 };
  // Scale up so the finite differences resolve field-sized numbers
  checkJacobian(
      state,
      [&](const NominalState& st) {
        auto obs = ekf::magneticField(st, measured, VARIANCE);
        for (auto& ob : obs) {
          ob.innovation *= 1e5;
          ob.jacobian = ob.jacobian * 1e5;
        }
        return obs;
      },
      1e-6, 1e-7);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Magnetic heading model", "[ekf][observation_models]") {
  static constexpr auto DECLINATION = 0.1;
  static constexpr auto NOISE = 1e-6;
  static constexpr auto HORIZONTAL = 2e-5;
  const auto state = ekf::test::typicalState();
  const auto field_n =
      Vec3{ HORIZONTAL * std::cos(DECLINATION), HORIZONTAL * std::sin(DECLINATION), 4.5e-5 };
  const auto measured = (grape::linalg::transpose(ekf::rotation(state)) * field_n) + state.mag_bias;
  // No innovation at the true heading, whatever the tilt. Otherwise, the heading error.
  for (const auto error : { 0., 0.5, -3. }) {
    auto turned = state;
    turned.attitude = ekf::expQuaternion(Vec3{ 0., 0., -error }) * state.attitude;
    const auto obs = ekf::magneticHeading(turned, measured, DECLINATION, NOISE)
                         .value_or(ekf::ScalarObservation{});
    CHECK(obs.innovation == Approx(error).margin(1e-9));
    CHECK(obs.jacobian(ekf::state::HEADING) == Approx(1.));
    CHECK(std::sqrt(obs.variance) == Approx(NOISE / HORIZONTAL));
  }

  // A vertical field has no heading
  const auto vertical = grape::linalg::transpose(ekf::rotation(state)) * Vec3{ 0., 0., 5e-5 };
  CHECK(!ekf::magneticHeading(state, vertical + state.mag_bias, 0., NOISE).has_value());
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Declination model", "[ekf][observation_models]") {
  const auto state = ekf::test::typicalState();
  checkJacobian(
      state,
      [&](const NominalState& st) {
        return std::array{ ekf::magneticDeclination(st, 0.1, VARIANCE).value() };
      },
      1e-9, 1e-1);  // field states are ~1e-5 T, so the Jacobian is ~1e5 /T
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
