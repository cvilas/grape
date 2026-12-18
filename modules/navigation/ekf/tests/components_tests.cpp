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
    out = down_sampler.push(ekf::ImuSample::fromRates(
        at(count * 2), RAW_DT, linalg::Vector3<ekf::Body>{ Vec3{ 0., 0., RATE } },
        linalg::Vector3<ekf::Body>{ Vec3{ ACCEL, 0., 0. } }));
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
