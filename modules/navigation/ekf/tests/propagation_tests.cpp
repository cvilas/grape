//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <chrono>
#include <cmath>
#include <optional>
#include <random>
#include <utility>

#include "catch2/catch_approx.hpp"
#include "catch2/catch_test_macros.hpp"
#include "grape/ekf/geodesy.h"
#include "grape/ekf/imu_down_sampler.h"
#include "grape/ekf/propagation.h"
#include "grape/ekf/state.h"
#include "test_helpers.h"

namespace {

using Catch::Approx;
using grape::ekf::Vec3;
using grape::ekf::test::checkNear;
namespace ekf = grape::ekf;
namespace linalg = grape::linalg;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

constexpr auto PERIOD = ekf::Seconds{ 0.01 };

//-------------------------------------------------------------------------------------------------
/// IMU sample that an ideal IMU at rest on the Earth would produce: it senses Earth rotation and
/// the reaction to gravity
auto restingImu(const ekf::NominalState& state) -> ekf::ImuSample {
  const auto c_bn = linalg::transpose(ekf::rotation(state));
  const auto latitude = state.position.latitude;
  const auto gravity = Vec3{ 0., 0., ekf::normalGravity(latitude, state.position.altitude) };
  return ekf::ImuSample::fromRates(ekf::Timestamp{}, PERIOD,
                                   linalg::Vector3<ekf::Body>{ c_bn * ekf::earthRate(latitude) },
                                   linalg::Vector3<ekf::Body>{ c_bn * (gravity * -1.) });
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A resting vehicle stays at rest", "[ekf][propagation]") {
  // Checks the signs of gravity, Earth rate and the attitude update against each other
  auto state = ekf::NominalState{};
  state.attitude =
      ekf::Quat::fromMatrix(ekf::fromEulerAngles({ .roll = 0.2, .pitch = -0.1, .yaw = 1. }));
  state.position = ekf::Geodetic{ .latitude = 0.9, .longitude = 0.1, .altitude = 100. };
  const auto initial = state;
  for (auto step = 0; step < 6000; ++step) {  // one minute
    state = ekf::predictState(state, restingImu(state));
  }
  const auto drift = ekf::difference(state, initial);
  checkNear(ekf::block<ekf::state::ATTITUDE>(drift), Vec3{}, 1e-9);
  checkNear(ekf::block<ekf::state::VELOCITY>(drift), Vec3{}, 1e-6);
  checkNear(ekf::block<ekf::state::POSITION>(drift), Vec3{}, 1e-4);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A constant body rate integrates to the expected rotation", "[ekf][propagation]") {
  // At the equator Earth rate is along north; with a level vehicle heading north, a body yaw rate
  // only turns heading
  auto state = ekf::NominalState{};
  auto imu = restingImu(state);
  static constexpr auto YAW_RATE = 0.5;
  imu.delta_angle =
      imu.delta_angle + linalg::Vector3<ekf::Body>{ Vec3{ 0., 0., YAW_RATE * PERIOD.count() } };
  for (auto step = 0; step < 100; ++step) {
    state = ekf::predictState(state, imu);
  }
  CHECK(ekf::eulerAngles(ekf::rotation(state)).yaw == Approx(YAW_RATE).epsilon(1e-6));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Accelerometer bias is removed in the frame it turns with", "[ekf][propagation]") {
  // The bias is fixed in the body. While the body turns, its contribution to a velocity increment
  // resolved at the start of the interval turns too: Exp(Δθ / 2) b dt, to second order.
  const auto unbiased = ekf::NominalState{};
  auto imu = restingImu(unbiased);
  static constexpr auto YAW_RATE = 2.;  // rad/s
  imu.delta_angle =
      imu.delta_angle + linalg::Vector3<ekf::Body>{ Vec3{ 0., 0., YAW_RATE * PERIOD.count() } };
  const auto bias = Vec3{ 0.2, -0.1, 0.05 };  // m/s²
  auto biased_imu = imu;
  biased_imu.delta_velocity = linalg::Vector3<ekf::Body>{
    imu.delta_velocity.coordinates() +
    (ekf::expMatrix(imu.delta_angle.coordinates() * 0.5) * bias * PERIOD.count())
  };
  auto biased = unbiased;
  biased.accel_bias = bias;
  const auto expected = ekf::predictState(unbiased, imu);
  const auto actual = ekf::predictState(biased, biased_imu);
  checkNear(actual.velocity, expected.velocity, 1e-12);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Transition matrix matches finite differences of the state prediction",
          "[ekf][propagation]") {
  // F is the Jacobian of predictState() with respect to the error state:
  //   column i ≈ (f(x ⊞ ε e_i) ⊟ f(x ⊞ -ε e_i)) / 2ε
  // Terms F neglects (gravity gradient, derivatives of Earth and transport rates) are below 1e-7.
  // ε is large because geodetic latitude resolves only ~1 nm (one ulp of 0.9 rad is 1e-16 rad).
  const auto state = ekf::test::typicalState();
  const auto imu = ekf::ImuSample{
    .time = ekf::Timestamp{},
    .delta_time = PERIOD,
    .delta_angle = linalg::Vector3<ekf::Body>{ Vec3{ 0.02, -0.01, 0.03 } },
    .delta_velocity = linalg::Vector3<ekf::Body>{ Vec3{ 0.5, -0.3, -9.6 } * PERIOD.count() },
  };
  const auto f_mat = ekf::transitionMatrix(state, imu);
  const auto nominal = ekf::predictState(state, imu);

  static constexpr auto EPS = 1e-3;
  for (auto col = 0UZ; col < ekf::state::SIZE; ++col) {
    auto error = ekf::StateVector{};
    error(col) = EPS;
    const auto plus = ekf::difference(ekf::predictState(ekf::inject(state, error), imu), nominal);
    const auto minus =
        ekf::difference(ekf::predictState(ekf::inject(state, error * -1.), imu), nominal);
    const auto numeric = (plus - minus) / (2. * EPS);
    for (auto row = 0UZ; row < ekf::state::SIZE; ++row) {
      INFO("F(" << row << ", " << col << ")");
      CHECK(f_mat(row, col) == Approx(numeric(row)).margin(1e-6));
    }
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Transition matrix matches finite differences of down-sampling and prediction",
          "[ekf][propagation]") {
  // The down-sampler rotates raw velocity increments with the gyro bias estimate, so a filter-rate
  // sample depends on the state too. F must be the Jacobian of the whole pipeline: raw samples ->
  // ImuDownSampler (with the state's gyro bias) -> predictState().
  static constexpr auto RAW_DT = ekf::Seconds{ 0.0025 };
  const auto raw = [](int index) {
    const auto step = static_cast<double>(index);
    return ekf::ImuSample{
      .time = ekf::Timestamp{} + std::chrono::microseconds{ 2500 * (index + 1) },
      .delta_time = RAW_DT,
      .delta_angle = linalg::Vector3<ekf::Body>{ Vec3{ 0.02, -0.01 * step, 0.03 } *
                                                 (RAW_DT.count() / PERIOD.count()) },
      .delta_velocity =
          linalg::Vector3<ekf::Body>{ Vec3{ 0.5, -0.3 + (0.1 * step), -9.6 } * RAW_DT.count() },
    };
  };
  const auto pipeline = [&raw](const ekf::NominalState& state) {
    auto down_sampler = ekf::ImuDownSampler{ PERIOD };
    auto out = std::optional<ekf::ImuDownSampler::Sample>{};
    for (auto index = 0; index < 4; ++index) {
      out = down_sampler.push(raw(index), state.gyro_bias);
    }
    REQUIRE(out.has_value());
    return std::pair{ ekf::predictState(state, *out), *out };
  };

  const auto state = ekf::test::typicalState();
  const auto [nominal, sample] = pipeline(state);
  const auto f_mat = ekf::transitionMatrix(state, sample, sample.gyro_bias_jacobians);
  static constexpr auto EPS = 1e-3;
  for (auto col = 0UZ; col < ekf::state::SIZE; ++col) {
    auto error = ekf::StateVector{};
    error(col) = EPS;
    const auto plus = ekf::difference(pipeline(ekf::inject(state, error)).first, nominal);
    const auto minus = ekf::difference(pipeline(ekf::inject(state, error * -1.)).first, nominal);
    const auto numeric = (plus - minus) / (2. * EPS);
    for (auto row = 0UZ; row < ekf::state::SIZE; ++row) {
      INFO("F(" << row << ", " << col << ")");
      CHECK(f_mat(row, col) == Approx(numeric(row)).margin(1e-6));
    }
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Covariance prediction keeps P symmetric and grows uncertainty", "[ekf][propagation]") {
  const auto state = ekf::test::typicalState();
  auto cov = linalg::identity<ekf::state::SIZE>() * 1e-4;
  const auto noise = ekf::ProcessNoise{
    .gyro_noise = 1e-3,
    .accel_noise = 3e-2,
    .gyro_bias_drift = 1e-4,
    .accel_bias_drift = 3e-4,
    .mag_field_drift = 1e-8,
    .mag_bias_drift = 1e-9,
  };
  const auto imu = restingImu(state);
  for (auto step = 0; step < 100; ++step) {
    cov = ekf::predictCovariance(cov, state, imu, noise);
  }
  checkNear(cov, linalg::transpose(cov), 0.);
  // Velocity uncertainty grows from attitude and accelerometer-bias uncertainty, position from
  // velocity
  static constexpr auto VEL = ekf::state::VELOCITY.index;
  static constexpr auto POS = ekf::state::POSITION.index;
  CHECK(cov(VEL, VEL) > 1e-4);
  CHECK(cov(POS, POS) > 1e-4);
  CHECK(cov(POS, VEL) > 0.);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
