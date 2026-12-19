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
  CHECK(buffer.full());
  CHECK(buffer.at(0).value == 2);
  CHECK(buffer.newest().value == 4);

  // popUpTo returns the newest sample at or before the time, discarding older ones
  const auto popped = buffer.popUpTo(at(35));
  REQUIRE(popped.has_value());
  CHECK(popped.value().value == 3);  // NOLINT(bugprone-unchecked-optional-access)
  CHECK(buffer.size() == 1);
  CHECK_FALSE(buffer.popUpTo(at(35)).has_value());

  // Emptied, it still refuses a sample that is not newer than those it had
  static_cast<void>(buffer.popUpTo(at(40)));
  CHECK_FALSE(buffer.push({ .time = at(40), .value = 4 }));
  buffer.clear();
  CHECK(buffer.push({ .time = at(40), .value = 4 }));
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
TEST_CASE("ImuDownSampler does not turn gyro bias into acceleration", "[ekf][imu_down_sampler]") {
  // A still, level IMU whose roll gyro reads a known bias. The body does not turn, so gravity's
  // reaction stays on body z: rotating the velocity increments by the measured angle would tilt it
  // into a false lateral acceleration of about g x bias x period / 2. (Not fromRates(): it takes
  // its rate as the body's, and would turn the bias into rotation within each sample.)
  static constexpr auto GRAVITY = 9.80665;  // m/s²
  static constexpr auto RAW_DT = Seconds{ 0.0025 };
  const auto bias = Vec3{ 0.1, 0., 0. };  // rad/s
  const auto still = [&bias](int ms) {
    return ekf::ImuSample{
      .time = at(ms),
      .delta_time = RAW_DT,
      .delta_angle = linalg::Vector3<ekf::Body>{ bias * RAW_DT.count() },
      .delta_velocity = linalg::Vector3<ekf::Body>{ Vec3{ 0., 0., -GRAVITY * RAW_DT.count() } },
    };
  };
  auto down_sampler = ekf::ImuDownSampler{ Seconds{ 0.01 } };
  CHECK_FALSE(down_sampler.pending().has_value());
  CHECK_FALSE(down_sampler.push(still(2), bias).has_value());
  CHECK_FALSE(down_sampler.push(still(4), bias).has_value());

  // Half way, the period so far, as it would be emitted
  const auto partial = down_sampler.pending();
  REQUIRE(partial.has_value());
  CHECK(partial->time == at(4));
  CHECK(partial->delta_time.count() == Approx(0.005));

  CHECK_FALSE(down_sampler.push(still(6), bias).has_value());
  const auto out = down_sampler.push(still(8), bias);
  REQUIRE(out.has_value());
  CHECK_FALSE(down_sampler.pending().has_value());
  const auto period = out->delta_time.count();
  checkNear(out->delta_angle.coordinates(), bias * period, 1e-12);  // as measured
  checkNear(out->delta_velocity.coordinates(), Vec3{ 0., 0., -GRAVITY * period }, 1e-12);
}
// NOLINTEND(bugprone-unchecked-optional-access)

//-------------------------------------------------------------------------------------------------
TEST_CASE("ImuDownSampler removes gyro bias before composing rotations",
          "[ekf][imu_down_sampler]") {
  // Coning: the rotation axis alternates between x and y. Rotations about changing axes do not
  // commute, so the bias must come off each raw increment, not off their composition.
  static constexpr auto RAW_DT = Seconds{ 0.0025 };
  static constexpr auto ANGLE = 0.05;        // rad per raw sample
  const auto bias = Vec3{ 0.1, -0.2, 0.3 };  // rad/s
  auto down_sampler = ekf::ImuDownSampler{ Seconds{ 0.01 } };
  auto truth = linalg::identity<3>();
  auto out = std::optional<ekf::ImuSample>{};
  for (auto i = 0; i < 4; ++i) {
    const auto true_angle = (i % 2 == 0) ? Vec3{ ANGLE, 0., 0. } : Vec3{ 0., ANGLE, 0. };
    truth = truth * ekf::expMatrix(true_angle);
    out = down_sampler.push(
        ekf::ImuSample{
            .time = at(3 * (i + 1)),
            .delta_time = RAW_DT,
            .delta_angle = linalg::Vector3<ekf::Body>{ true_angle + (bias * RAW_DT.count()) },
            .delta_velocity = linalg::Vector3<ekf::Body>{ Vec3{} },
        },
        bias);
  }
  REQUIRE(out.has_value());
  // What predictState() does with it: remove the bias over the period
  // NOLINTNEXTLINE(bugprone-unchecked-optional-access)
  const auto corrected = out->delta_angle.coordinates() - (bias * out->delta_time.count());
  checkNear(ekf::expMatrix(corrected), truth, 1e-12);
}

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
  CHECK(estimator.variance() < 0.1);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
