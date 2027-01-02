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
#include "grape/ekf/simulation.h"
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
TEST_CASE("Prediction follows a moving vehicle", "[ekf][propagation]") {
  // An ideal IMU on a fast vehicle in a wide turn: at 100 m/s, neglecting the Coriolis acceleration
  // would be 0.4 m/s out after a minute, and the rotation of NED along the path 0.1 m/s or more
  auto config = ekf::SimulationConfig{};
  config.speed = 100.;
  config.turn_radius = 5000.;
  config.gyro_noise = config.accel_noise = 0.;
  config.gyro_bias = config.accel_bias = Vec3{};
  auto sim = ekf::Simulator{ config };
  const auto start = sim.truth(sim.time());
  auto state = ekf::NominalState{};
  state.attitude = ekf::Quat::fromMatrix(start.attitude);
  state.position = start.position;
  while (sim.time() - ekf::Simulator::startTime() < std::chrono::seconds{ 60 }) {
    state = ekf::predictState(state, sim.next().imu);
  }
  const auto truth = sim.truth(sim.time());
  checkNear(ekf::rotation(state), truth.attitude, 1e-5);
  checkNear(state.velocity, truth.velocity, 0.01);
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
/// Checks F against central differences of a state prediction:
///   column i ≈ (f(x ⊞ ε e_i) ⊟ f(x ⊞ -ε e_i)) / 2ε
/// Terms F neglects (gravity gradient, derivatives of Earth and transport rates) are below 1e-7.
/// ε is large because geodetic latitude resolves only ~1 nm (one ulp of 0.9 rad is 1e-16 rad),
/// which still makes position the least exact.
template <typename Predict>
void checkTransition(const ekf::Covariance& f_mat, const ekf::NominalState& state,
                     Predict predict) {
  static constexpr auto EPS = 1e-3;
  static constexpr auto POSITION = ekf::state::POSITION.index;
  for (auto col = 0UZ; col < ekf::state::SIZE; ++col) {
    auto error = ekf::StateVector{};
    error(col) = EPS;
    const auto numeric = ekf::difference(predict(ekf::inject(state, error)),
                                         predict(ekf::inject(state, error * -1.))) /
                         (2. * EPS);
    for (auto row = 0UZ; row < ekf::state::SIZE; ++row) {
      const auto margin = ((row >= POSITION) && (row < POSITION + 3UZ)) ? 1e-6 : 3e-7;
      INFO("F(" << row << ", " << col << ")");
      CHECK(f_mat(row, col) == Approx(numeric(row)).epsilon(0.).margin(margin));
    }
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Transition matrix matches finite differences of the state prediction",
          "[ekf][propagation]") {
  const auto state = ekf::test::typicalState();
  const auto imu = ekf::ImuSample{
    .time = ekf::Timestamp{},
    .delta_time = PERIOD,
    .delta_angle = linalg::Vector3<ekf::Body>{ Vec3{ 0.02, -0.01, 0.03 } },
    .delta_velocity = linalg::Vector3<ekf::Body>{ Vec3{ 0.5, -0.3, -9.6 } * PERIOD.count() },
  };
  checkTransition(ekf::transitionMatrix(state, imu), state,
                  [&imu](const auto& from) { return ekf::predictState(from, imu); });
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
  const auto sample = pipeline(state).second;
  checkTransition(ekf::transitionMatrix(state, sample, sample.gyro_bias_jacobians), state,
                  [&pipeline](const auto& from) { return pipeline(from).first; });
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Covariance prediction keeps P symmetric and grows uncertainty", "[ekf][propagation]") {
  const auto state = ekf::test::typicalState();
  const auto prior = linalg::identity<ekf::state::SIZE>() * 1e-4;
  const auto noise = ekf::ProcessNoise{
    .gyro_noise = 0.01,
    .accel_noise = 0.02,
    .gyro_bias_drift = 0.03,
    .accel_bias_drift = 0.04,
    .mag_field_drift = 0.05,
    .mag_bias_drift = 0.06,
  };
  const auto imu = restingImu(state);
  const auto cov = ekf::predictCovariance(prior, state, imu, noise);
  checkNear(cov, linalg::transpose(cov), 0.);
  // F P Fᵀ, and the variance each random walk adds over the period
  const auto f_mat = ekf::transitionMatrix(state, imu);
  const auto added = cov - (f_mat * prior * linalg::transpose(f_mat));
  auto expected = ekf::Covariance{};
  const auto set = [&expected](ekf::StateBlock block, double density) {
    ekf::setVariance(expected, block, density * density * PERIOD.count());
  };
  set(ekf::state::ATTITUDE, noise.gyro_noise);
  set(ekf::state::VELOCITY, noise.accel_noise);
  set(ekf::state::GYRO_BIAS, noise.gyro_bias_drift);
  set(ekf::state::ACCEL_BIAS, noise.accel_bias_drift);
  set(ekf::state::MAG_FIELD, noise.mag_field_drift);
  set(ekf::state::MAG_BIAS, noise.mag_bias_drift);
  checkNear(added, expected, 1e-15);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
