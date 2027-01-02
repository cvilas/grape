//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <chrono>
#include <cmath>
#include <optional>

#include "catch2/catch_approx.hpp"
#include "catch2/catch_test_macros.hpp"
#include "grape/ekf/height_bias_estimator.h"
#include "grape/ekf/imu_down_sampler.h"
#include "grape/ekf/simulation.h"
#include "grape/ekf/time_buffer.h"
#include "test_helpers.h"

namespace {

using Catch::Approx;
using grape::ekf::Seconds;
using grape::ekf::Timestamp;
using grape::ekf::Vec3;
using grape::ekf::test::checkNear;
namespace ekf = grape::ekf;
namespace linalg = grape::linalg;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

struct Item {
  Timestamp time;
  int value{ 0 };
};

auto at(int milliseconds) -> Timestamp {
  return Timestamp{ std::chrono::milliseconds{ milliseconds } };
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("TimeBuffer keeps samples in time order", "[ekf][time_buffer]") {
  auto buffer = ekf::TimeBuffer<Item, 3>{};
  CHECK(buffer.push({ .time = at(10), .value = 1 }));
  CHECK(buffer.push({ .time = at(20), .value = 2 }));
  // Not newer than the newest: refused
  CHECK_FALSE(buffer.push({ .time = at(20), .value = 3 }));
  CHECK_FALSE(buffer.push({ .time = at(15), .value = 3 }));
  CHECK(buffer.size() == 2);

  // Full: the oldest is dropped
  CHECK(buffer.push({ .time = at(30), .value = 3 }));
  CHECK(buffer.push({ .time = at(40), .value = 4 }));
  CHECK(buffer.size() == 3);
  CHECK(buffer.at(0).value == 2);
  CHECK(buffer.at(2).value == 4);

  // popUpTo returns the newest sample at or before the time, discarding older ones
  const auto popped = buffer.popUpTo(at(35));
  REQUIRE(popped.has_value());
  CHECK(popped.value().value == 3);  // NOLINT(bugprone-unchecked-optional-access)
  CHECK(buffer.size() == 1);
  CHECK_FALSE(buffer.popUpTo(at(35)).has_value());

  // Emptied, it still refuses a sample that is not newer than those it had
  CHECK(buffer.popUpTo(at(40)).has_value());
  CHECK(buffer.size() == 0);
  CHECK_FALSE(buffer.push({ .time = at(40), .value = 4 }));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("ImuDownSampler preserves rotation and velocity change", "[ekf][imu_down_sampler]") {
  // A body spinning at a constant rate about z with a constant specific force along body x.
  // Over T, in the starting body frame: Δθ = ω T, Δv = a/ω [sin ωT, 1 - cos ωT, 0].
  static constexpr auto RATE = 20.;   // rad/s, fast enough that the rotation matters
  static constexpr auto ACCEL = 9.8;  // m/s²
  static constexpr auto RAW_DT = Seconds{ 0.0025 };
  auto down_sampler = ekf::ImuDownSampler{ Seconds{ 0.01 } };

  auto out = std::optional<ekf::ImuSample>{};
  auto count = 0;
  while (!out) {
    ++count;
    out = down_sampler.push(
        ekf::ImuSample::fromRates(at(count * 2), RAW_DT,
                                  linalg::Vector3<ekf::Body>{ Vec3{ 0., 0., RATE } },
                                  linalg::Vector3<ekf::Body>{ Vec3{ ACCEL, 0., 0. } }),
        Vec3{});
  }
  CHECK(count == 4);
  const auto period = out->delta_time.count();
  CHECK(period == Approx(0.01));
  checkNear(out->delta_angle.coordinates(), Vec3{ 0., 0., RATE * period }, 1e-12);
  const auto angle = RATE * period;
  // fromRates() integrates each raw interval by the mid-point rule: error O(a ω² dt³) per sample
  checkNear(out->delta_velocity.coordinates(),
            Vec3{ std::sin(angle), 1. - std::cos(angle), 0. } * (ACCEL / RATE), 2e-5);
}

//-------------------------------------------------------------------------------------------------
// NOLINTBEGIN(bugprone-unchecked-optional-access)
TEST_CASE("ImuDownSampler removes gyro bias before composing rotations",
          "[ekf][imu_down_sampler]") {
  // Coning: the rotation axis alternates between x and y. Rotations about changing axes do not
  // commute, so the bias must come off each raw increment, not off their composition. Velocity
  // increments must turn by the true rotation: turned by the measured one, gravity's reaction would
  // tilt into a false lateral acceleration.
  static constexpr auto RAW_DT = Seconds{ 0.003 };  // three make 9 ms, nearer 10 ms than four do
  static constexpr auto ANGLE = 0.05;               // rad per raw sample
  const auto bias = Vec3{ 0.1, -0.2, 0.3 };         // rad/s
  const auto delta_velocity = Vec3{ 0.1, 0., -9.8 } * RAW_DT.count();
  auto down_sampler = ekf::ImuDownSampler{ Seconds{ 0.01 } };
  CHECK_FALSE(down_sampler.pending().has_value());
  auto turn = linalg::identity<3>();
  auto velocity = Vec3{};
  auto out = std::optional<ekf::ImuSample>{};
  for (auto i = 1; i <= 3; ++i) {
    const auto true_angle = (i % 2 == 0) ? Vec3{ 0., ANGLE, 0. } : Vec3{ ANGLE, 0., 0. };
    velocity = velocity + (turn * delta_velocity);
    turn = turn * ekf::expMatrix(true_angle);
    CHECK_FALSE(out.has_value());
    out = down_sampler.push(
        ekf::ImuSample{
            .time = at(3 * i),
            .delta_time = RAW_DT,
            .delta_angle = linalg::Vector3<ekf::Body>{ true_angle + (bias * RAW_DT.count()) },
            .delta_velocity = linalg::Vector3<ekf::Body>{ delta_velocity },
        },
        bias);
    if (i == 2) {  // the period so far, as it would be emitted
      const auto partial = down_sampler.pending();
      REQUIRE(partial.has_value());
      CHECK(partial->time == at(6));
      CHECK(partial->delta_time.count() == Approx(0.006));
    }
  }
  REQUIRE(out.has_value());
  CHECK_FALSE(down_sampler.pending().has_value());
  // What predictState() does with it: remove the bias over the period
  const auto corrected = out->delta_angle.coordinates() - (bias * out->delta_time.count());
  checkNear(ekf::expMatrix(corrected), turn, 1e-12);
  checkNear(out->delta_velocity.coordinates(), velocity, 1e-12);
}
// NOLINTEND(bugprone-unchecked-optional-access)

//-------------------------------------------------------------------------------------------------
TEST_CASE("The simulated accelerometer does not depend on gyro errors", "[ekf][simulation]") {
  // The body turns by its true rotation, whatever the gyro reports: the same draws of noise, with
  // and without gyro bias, give the same velocity increments
  auto with_bias = ekf::SimulationConfig{};
  with_bias.gyro_bias = Vec3{ 0.1, -0.1, 0.1 };  // rad/s
  auto without_bias = with_bias;
  without_bias.gyro_bias = Vec3{};
  auto sim_a = ekf::Simulator{ with_bias };
  auto sim_b = ekf::Simulator{ without_bias };
  for (auto step = 0; step < 4000; ++step) {  // through the still period and into the turn
    const auto biased = sim_a.next().imu;
    const auto unbiased = sim_b.next().imu;
    REQUIRE(biased.delta_velocity.coordinates() == unbiased.delta_velocity.coordinates());
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("HeightBiasEstimator learns a constant offset", "[ekf][height_bias_estimator]") {
  auto estimator = ekf::HeightBiasEstimator{ 0.01 };
  estimator.reset(0., 100.);
  for (auto i = 0; i < 100; ++i) {
    estimator.predict(Seconds{ 0.1 });
    estimator.update(12., 1.);
  }
  // The 0 ± 10 m prior still pulls slightly: its weight is ~1e-4 after 100 updates
  CHECK(estimator.bias() == Approx(12.).margin(5e-3));
  const auto variance = estimator.variance();
  CHECK(variance < 0.1);
  // It may have drifted since
  estimator.predict(Seconds{ 100. });
  CHECK(estimator.variance() == Approx(variance + (0.01 * 0.01 * 100.)));
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
