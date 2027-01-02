//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <limits>
#include <numbers>
#include <optional>

#include "catch2/catch_approx.hpp"
#include "catch2/catch_test_macros.hpp"
#include "grape/ekf/estimator.h"
#include "grape/ekf/geodesy.h"
#include "grape/ekf/simulation.h"
#include "test_helpers.h"

namespace {

namespace ekf = grape::ekf;
namespace linalg = grape::linalg;
using ekf::Vec3;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

constexpr auto DEG = std::numbers::pi / 180.;
constexpr auto NOT_A_NUMBER = std::numeric_limits<double>::quiet_NaN();

//-------------------------------------------------------------------------------------------------
/// @return Copy of a sample with a value that is not finite
auto poisoned(ekf::ImuSample sample) -> ekf::ImuSample {
  sample.delta_velocity = linalg::Vector3<ekf::Body>{ Vec3{ NOT_A_NUMBER, 0., 0. } };
  return sample;
}
auto poisoned(ekf::GnssSample sample) -> ekf::GnssSample {
  sample.velocity = linalg::Vector3<ekf::Ned>{ Vec3{ NOT_A_NUMBER, 0., 0. } };
  return sample;
}
auto poisoned(ekf::GnssHeadingSample sample) -> ekf::GnssHeadingSample {
  sample.heading = NOT_A_NUMBER;
  return sample;
}
auto poisoned(ekf::BaroSample sample) -> ekf::BaroSample {
  sample.altitude = NOT_A_NUMBER;
  return sample;
}
auto poisoned(ekf::MagSample sample) -> ekf::MagSample {
  sample.field = linalg::Vector3<ekf::Body>{ Vec3{ NOT_A_NUMBER, 0., 0. } };
  return sample;
}

//-------------------------------------------------------------------------------------------------
/// Estimate errors against truth, and their 1σ
struct Errors {
  double time{ 0. };  //!< Since the start (s)
  Vec3 attitude;      //!< Rotation vector C_true C_estᵀ, NED (rad)
  Vec3 velocity;      //!< (m/s)
  Vec3 position;      //!< NED (m)
  Vec3 attitude_std;
  Vec3 velocity_std;
  Vec3 position_std;
};

//-------------------------------------------------------------------------------------------------
auto errors(const ekf::Estimate& est, const ekf::Truth& truth) -> Errors {
  const auto delta = truth.attitude * linalg::transpose(est.attitude.matrix());
  return {
    .time = ekf::Seconds{ est.time - ekf::Simulator::startTime() }.count(),
    .attitude = ekf::logQuaternion(ekf::Quat::fromMatrix(delta)),
    .velocity = truth.velocity - est.velocity.coordinates(),
    .position = ekf::displacementNed(est.position, truth.position),
    .attitude_std = est.attitude_std.coordinates(),
    .velocity_std = est.velocity_std.coordinates(),
    .position_std = est.position_std.coordinates(),
  };
}

//-------------------------------------------------------------------------------------------------
/// Which simulated sources reach the estimator
struct Sources {
  bool gnss_heading{ true };
  bool mag{ true };
  double gnss_outage_start{ -1. };      //!< (s)
  double gnss_outage_end{ -1. };        //!< (s)
  double imu_outage_start{ -1. };       //!< No samples at all, as when a reader is lapped (s)
  double imu_outage_end{ -1. };         //!< (s)
  double baro_step{ 0. };               //!< Added to barometer readings from baro_step_start (m)
  double baro_step_start{ -1. };        //!< (s)
  double gnss_jump{ 0. };               //!< Added north to GNSS positions from gnss_jump_start (m)
  double gnss_jump_start{ -1. };        //!< (s)
  bool poisoned{ false };               //!< Push a non-finite copy of every sample before it
  double mag_disturbance{ 0. };         //!< Added to the body-z magnetometer reading, over (T):
  double mag_disturbance_start{ -1. };  //!< (s)
  double mag_disturbance_end{ -1. };    //!< (s)
};

//-------------------------------------------------------------------------------------------------
/// Runs a simulated flight, calling `observe` once a second with the estimate errors
auto fly(const ekf::SimulationConfig& sim_config, const ekf::Config& config, double duration,
         const Sources& sources, const std::function<void(const Errors&)>& observe)
    -> ekf::Estimator {
  auto sim = ekf::Simulator{ sim_config };
  auto estimator = ekf::Estimator::create(config);
  REQUIRE(estimator.has_value());
  auto next_observation = 1.;
  const auto push = [&estimator, &sources](const auto& sample) {
    if (sources.poisoned) {
      estimator->push(poisoned(sample));
    }
    estimator->push(sample);
  };
  while (ekf::Seconds{ sim.time() - ekf::Simulator::startTime() }.count() < duration) {
    const auto samples = sim.next();
    const auto now = ekf::Seconds{ samples.imu.time - ekf::Simulator::startTime() }.count();
    if ((now >= sources.imu_outage_start) && (now < sources.imu_outage_end)) {
      continue;
    }
    const auto in_outage = (now >= sources.gnss_outage_start) && (now < sources.gnss_outage_end);
    if (samples.gnss && !in_outage) {
      auto gnss = *samples.gnss;
      if (now >= sources.gnss_jump_start) {
        gnss.position = ekf::displace(gnss.position, Vec3{ sources.gnss_jump, 0., 0. });
      }
      push(gnss);
    }
    if (samples.gnss_heading && sources.gnss_heading && !in_outage) {
      push(*samples.gnss_heading);
    }
    if (samples.baro) {
      auto baro = *samples.baro;
      baro.altitude += (now >= sources.baro_step_start) ? sources.baro_step : 0.;
      push(baro);
    }
    if (samples.mag && sources.mag) {
      auto mag = *samples.mag;
      if ((now >= sources.mag_disturbance_start) && (now < sources.mag_disturbance_end)) {
        mag.field = linalg::Vector3<ekf::Body>{ mag.field.coordinates() +
                                                Vec3{ 0., 0., sources.mag_disturbance } };
      }
      push(mag);
    }
    push(samples.imu);
    if (const auto est = estimator->estimate(); est && (now >= next_observation)) {
      next_observation += 1.;
      observe(errors(*est, sim.truth(est->time)));
    }
  }
  return std::move(*estimator);
}

//-------------------------------------------------------------------------------------------------
/// Counts how often each error is within 3σ: a consistent filter is nearly always
struct Consistency {
  int samples{ 0 };
  int within{ 0 };
  void add(double error, double std_dev) {
    ++samples;
    within += (std::fabs(error) <= 3. * std_dev) ? 1 : 0;
  }
  [[nodiscard]] auto fraction() const -> double {
    return static_cast<double>(within) / static_cast<double>(samples);
  }
};

//-------------------------------------------------------------------------------------------------
TEST_CASE("Invalid configurations are refused", "[ekf][estimator]") {
  const auto accepted = [](const std::function<void(ekf::Config&)>& change) {
    auto config = ekf::Config{};
    change(config);
    return ekf::Estimator::create(config).has_value();
  };
  using ekf::Config;
  CHECK(accepted([](Config&) {}));
  CHECK_FALSE(accepted([](Config& cfg) { cfg.process_noise.gyro_noise = 0.; }));
  CHECK_FALSE(accepted([](Config& cfg) { cfg.process_noise.gyro_bias_drift = -1.; }));
  CHECK_FALSE(accepted([](Config& cfg) { cfg.baro.enabled = false; }));  // the height reference
  CHECK_FALSE(accepted([](Config& cfg) { cfg.gnss.delay = 2. * cfg.max_delay; }));
  CHECK_FALSE(accepted([](Config& cfg) { cfg.imu.filter_period = 1.5 * cfg.max_delay; }));
  // A fix with no height
  CHECK_FALSE(accepted([](Config& cfg) { cfg.gnss.min_fix = ekf::GnssFix::Fix2D; }));
  // A horizon longer than the buffers can hold
  CHECK_FALSE(accepted([](Config& cfg) { cfg.max_delay = ekf::Seconds{ 2. }; }));
  // A baseline with no direction
  CHECK_FALSE(accepted([](Config& cfg) { cfg.gnss_heading.enabled = true; }));
  // Values that are not finite
  CHECK_FALSE(accepted([](Config& cfg) { cfg.mag.declination = NOT_A_NUMBER; }));
  CHECK_FALSE(accepted([](Config& cfg) {
    cfg.gnss.antenna = decltype(cfg.gnss.antenna){ Vec3{ 0., NOT_A_NUMBER, 0. } };
  }));
  CHECK_FALSE(accepted([](Config& cfg) {
    cfg.gnss_heading.enabled = true;
    cfg.gnss_heading.baseline = decltype(cfg.gnss_heading.baseline){ Vec3{ NOT_A_NUMBER, 1., 0. } };
  }));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A fast magnetometer gives true heading without dual-antenna GNSS", "[ekf][estimator]") {
  // A 1 kHz magnetometer would fill a 64-sample buffer in 64 ms, long before its samples reach a
  // fusion horizon 200 ms back. The estimator keeps no more than it can fuse.
  auto sim = ekf::SimulationConfig{};
  sim.mag_period = ekf::Seconds{ 0.001 };
  const auto est = fly(sim, ekf::test::matchingConfig(sim), 30., { .gnss_heading = false },
                       [](const Errors& err) {
                         if (err.time > 20.) {
                           CHECK(std::fabs(err.attitude(2)) < 2. * DEG);
                         }
                       });
  CHECK(est.status().mag.fusing);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("The fusion horizon trails the newest IMU sample by max_delay", "[ekf][estimator]") {
  // At 3 ms, raw samples make 9 ms filter periods, not the nominal 10 ms: a horizon counted in
  // filter periods would fall short of max_delay
  auto sim = ekf::SimulationConfig{};
  sim.imu_period = ekf::Seconds{ 0.003 };
  const auto config = ekf::test::matchingConfig(sim);
  const auto est = fly(sim, config, 5., {}, [](const Errors&) {});
  const auto estimate = est.estimate();
  REQUIRE(estimate.has_value());
  const auto newest = estimate->time;  // NOLINT(bugprone-unchecked-optional-access)
  // The estimate is at the newest raw sample: up to a filter period past the newest filter sample,
  // which the horizon trails by less than max_delay plus one filter period
  const auto lag = ekf::Seconds{ newest - est.status().fusion_time };
  CHECK(lag >= config.max_delay);
  CHECK(lag < config.max_delay + (2. * config.imu.filter_period));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Every raw IMU sample moves the estimate, once", "[ekf][estimator]") {
  // 400 Hz IMU into a 100 Hz filter: three of every four samples do not complete a filter period,
  // and the estimate must follow them too. A repeat would add its motion to a filter period twice,
  // and only the filter period's time would be checked. Every IMU sample is pushed twice to one
  // estimator: it must estimate exactly as one that saw each once.
  const auto sim_config = ekf::SimulationConfig{};
  const auto config = ekf::test::matchingConfig(sim_config);
  REQUIRE(sim_config.imu_period < config.imu.filter_period);
  auto sim = ekf::Simulator{ sim_config };
  auto once = ekf::Estimator::create(config);
  auto twice = ekf::Estimator::create(config);
  REQUIRE(once.has_value());
  REQUIRE(twice.has_value());
  auto estimates = 0;
  auto behind = 0;
  while (ekf::Seconds{ sim.time() - ekf::Simulator::startTime() }.count() < 5.) {
    const auto samples = sim.next();
    samples.forEach([&once, &twice](const auto& sample) {
      once->push(sample);
      twice->push(sample);
    });
    CHECK_FALSE(twice->push(samples.imu));
    if (const auto est = once->estimate()) {
      ++estimates;
      behind += (est->time == samples.imu.time) ? 0 : 1;
    }
  }
  CHECK(estimates > 1000);
  CHECK(behind == 0);
  const auto expected = once->estimate();
  const auto actual = twice->estimate();
  REQUIRE(expected.has_value());
  REQUIRE(actual.has_value());
  // NOLINTBEGIN(bugprone-unchecked-optional-access)
  CHECK(actual->time == expected->time);
  ekf::test::checkNear(actual->velocity.coordinates(), expected->velocity.coordinates(), 0.);
  ekf::test::checkNear(ekf::displacementNed(expected->position, actual->position), Vec3{}, 0.);
  // NOLINTEND(bugprone-unchecked-optional-access)
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("The estimator aligns while still, then navigates", "[ekf][estimator]") {
  const auto sim = ekf::SimulationConfig{};
  auto first = -1.;
  const auto est = fly(sim, ekf::test::matchingConfig(sim), 4., {}, [&first](const Errors& err) {
    if (first < 0.) {
      first = err.time;
      // Levelled from the accelerometer, heading from the magnetometer
      CHECK(std::hypot(err.attitude(0), err.attitude(1)) < 1. * DEG);
      CHECK(std::fabs(err.attitude(2)) < 5. * DEG);
    }
  });
  // Alignment needs max_delay plus the alignment time of still data
  CHECK(first > 1.);
  CHECK(first < 2.);
  CHECK(est.status().phase == ekf::Phase::Running);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Alignment levels a still vehicle and measures its gyro bias", "[ekf][estimator]") {
  auto config = ekf::Config{};
  config.alignment.gyro_bias_std = 1e-4;  // little enough to keep the average
  config.imu.gyro_bias_limit = 0.025;     // less than the z axis has
  static constexpr auto PERIOD = ekf::Seconds{ 0.01 };
  const auto bias = Vec3{ 0.02, -0.01, 0.03 };
  const auto euler = ekf::EulerAngles{ .roll = 0.3, .pitch = -0.2, .yaw = 0. };
  const auto c_nb = ekf::fromEulerAngles(euler);
  const auto force = linalg::transpose(c_nb) * Vec3{ 0., 0., -9.81 };
  // Moved half a second in, by turning or by lifting: alignment must start again
  struct Jolt {
    Vec3 rate;
    Vec3 force;
  };
  static constexpr auto TURN = Vec3{ 1., 0., 0. };  // rad/s
  for (const auto& jolt : {
           Jolt{ .rate = TURN, .force = Vec3{} },
           Jolt{ .rate = Vec3{}, .force = force },
       }) {
    auto estimator = ekf::Estimator::create(config);
    REQUIRE(estimator.has_value());
    auto time = ekf::Seconds{ 0. };
    while (!estimator->estimate() && (time.count() < 5.)) {
      const auto moved = std::fabs(time.count() - 0.5) < (PERIOD.count() / 2.);
      time += PERIOD;
      estimator->push(ekf::ImuSample::fromRates(
          ekf::Timestamp{ std::chrono::duration_cast<ekf::Timestamp::duration>(time) }, PERIOD,
          linalg::Vector3<ekf::Body>{ bias + (moved ? jolt.rate : Vec3{}) },
          linalg::Vector3<ekf::Body>{ force + (moved ? jolt.force : Vec3{}) }));
    }
    const auto expected = ekf::Seconds{ 0.5 } + config.alignment.duration + config.max_delay;
    CHECK(time.count() == Catch::Approx(expected.count()).margin(0.03));
    ekf::test::checkNear(ekf::rotation(estimator->state()), c_nb, 1e-3);
    // Corrections begin with the next samples, and clamp the bias
    for (auto i = 0; i < 2; ++i) {
      time += PERIOD;
      estimator->push(ekf::ImuSample::fromRates(
          ekf::Timestamp{ std::chrono::duration_cast<ekf::Timestamp::duration>(time) }, PERIOD,
          linalg::Vector3<ekf::Body>{ bias }, linalg::Vector3<ekf::Body>{ force }));
    }
    ekf::test::checkNear(estimator->state().gyro_bias, Vec3{ 0.02, -0.01, 0.025 }, 1e-4);
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Poor GNSS fixes are ignored, and claims of perfection doubted", "[ekf][estimator]") {
  const auto sim_config = ekf::SimulationConfig{};
  auto sim = ekf::Simulator{ sim_config };
  auto estimator = ekf::Estimator::create(ekf::test::matchingConfig(sim_config));
  REQUIRE(estimator.has_value());
  const auto fly_until = [&sim, &estimator](double end, const auto& change) {
    while (ekf::Seconds{ sim.time() - ekf::Simulator::startTime() }.count() < end) {
      auto samples = sim.next();
      if (samples.gnss) {
        change(*samples.gnss);
      }
      if (samples.gnss_heading) {
        samples.gnss_heading->accuracy = 0.;
      }
      samples.forEach([&estimator](const auto& sample) { estimator->push(sample); });
    }
  };
  fly_until(2., [](ekf::GnssSample& gnss) { gnss.fix = ekf::GnssFix::Fix2D; });
  fly_until(2.5, [](ekf::GnssSample& gnss) { gnss.horizontal_accuracy = 100.; });
  fly_until(3., [](ekf::GnssSample& gnss) { gnss.vertical_accuracy = 100.; });
  fly_until(3.5, [](ekf::GnssSample& gnss) { gnss.speed_accuracy = 100.; });
  const auto& status = estimator->status();
  CHECK_FALSE(status.gnss_position.last_fused.has_value());
  // Variances of zero would make the update singular
  fly_until(5., [](ekf::GnssSample& gnss) {
    gnss.horizontal_accuracy = gnss.vertical_accuracy = gnss.speed_accuracy = 0.;
  });
  CHECK(status.gnss_position.fused > 0);
  CHECK(status.gnss_velocity.fused > 0);
  CHECK(status.gnss_height.fused > 0);
  CHECK(status.gnss_heading.fused > 0);
  CHECK(status.numerical_failures == 0);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("With all sensors, errors are small and consistent with the covariance",
          "[ekf][estimator]") {
  // With the barometer as height reference, altitude follows the barometer from a datum set by
  // the first GNSS fix. Absolute altitude carries that fix's error, a constant; the covariance
  // describes the error relative to the datum.
  // Samples with values that are not finite, pushed along with the good ones, must change nothing.
  const auto sim = ekf::SimulationConfig{};
  auto consistency = Consistency{};
  auto datum_error = std::optional<double>{};
  const auto est =
      fly(sim, ekf::test::matchingConfig(sim), 90., { .poisoned = true }, [&](const Errors& err) {
        if (err.time < 20.) {
          return;
        }
        if (!datum_error) {
          datum_error = err.position(2);
          CHECK(std::fabs(err.position(2)) < 3. * sim.gnss_height_std);
        }
        const auto vertical = err.position(2) - datum_error.value_or(0.);
        for (auto i = 0UZ; i < 3UZ; ++i) {
          consistency.add(err.attitude(i), err.attitude_std(i));
          consistency.add(err.velocity(i), err.velocity_std(i));
        }
        consistency.add(err.position(0), err.position_std(0));
        consistency.add(err.position(1), err.position_std(1));
        consistency.add(vertical, err.position_std(2));
        CHECK(std::hypot(err.attitude(0), err.attitude(1)) < 1. * DEG);
        CHECK(std::fabs(err.attitude(2)) < 1. * DEG);
        CHECK(linalg::norm(err.velocity) < 0.3);
        CHECK(std::hypot(err.position(0), err.position(1)) < 1.);
        CHECK(std::fabs(vertical) < 1.);
      });
  CHECK(consistency.fraction() > 0.95);
  const auto& status = est.status();
  CHECK(status.numerical_failures == 0);
  CHECK(status.gnss_position.rejected == 0);
  CHECK(status.gnss_heading.fusing);
  // Biases are learnt, to within the filter's own 3σ. The vertical hard-iron offset is the least
  // observable: in level flight it is nearly indistinguishable from the vertical Earth field.
  const auto& state = est.state();
  const auto& cov = est.covariance();
  const auto check_bias = [&cov](ekf::StateBlock block, const Vec3& estimate, const Vec3& truth) {
    for (auto i = 0UZ; i < 3UZ; ++i) {
      const auto idx = block.index + i;
      INFO("state " << idx);
      CHECK(std::fabs(estimate(i) - truth(i)) < 3. * std::sqrt(cov(idx, idx)));
    }
  };
  check_bias(ekf::state::GYRO_BIAS, state.gyro_bias, sim.gyro_bias);
  check_bias(ekf::state::ACCEL_BIAS, state.accel_bias, sim.accel_bias);
  check_bias(ekf::state::MAG_BIAS, state.mag_bias, sim.mag_bias);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A field with no horizontal part gives no heading at alignment", "[ekf][estimator]") {
  // As at a magnetic pole: the heading from it is arbitrary, and must not be trusted
  auto sim = ekf::SimulationConfig{};
  sim.earth_field = Vec3{ 0., 0., 5e-5 };
  auto config = ekf::test::matchingConfig(sim);
  config.gnss_heading.enabled = false;
  auto heading_std = -1.;
  auto heading_error = 0.;
  static_cast<void>(fly(sim, config, 2., { .gnss_heading = false }, [&](const Errors& err) {
    if (heading_std < 0.) {
      heading_std = err.attitude_std(2);
      heading_error = err.attitude(2);
    }
  }));
  REQUIRE(heading_std > 0.);
  CHECK(heading_std > 0.9 * config.alignment.unknown_heading_std);
  CHECK(heading_error == Catch::Approx(sim.initial_yaw).margin(0.05));  // left at zero
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Heading is learnt from GNSS velocity once the vehicle accelerates", "[ekf][estimator]") {
  // No heading sensor at all. Heading starts unknown (zero, 17° off) and becomes observable when
  // the vehicle accelerates: the accelerometer's horizontal specific force, rotated by a wrong
  // heading, predicts a velocity change in the wrong direction.
  const auto sim = ekf::SimulationConfig{};
  auto config = ekf::test::matchingConfig(sim);
  config.mag.fusion = ekf::MagFusion::Disabled;
  // How well depends on how hard the vehicle manoeuvres: check against the filter's own 3σ
  fly(sim, config, 60., { .gnss_heading = false, .mag = false }, [](const Errors& err) {
    if (err.time > 30.) {
      CHECK(std::fabs(err.attitude(2)) < 3. * err.attitude_std(2));
      CHECK(std::fabs(err.attitude(2)) < 5. * DEG);
    }
  });
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Dead reckoning bridges a GNSS outage", "[ekf][estimator]") {
  const auto sim = ekf::SimulationConfig{};
  auto worst = 0.;
  fly(sim, ekf::test::matchingConfig(sim), 50.,
      { .gnss_outage_start = 20., .gnss_outage_end = 30. }, [&worst](const Errors& err) {
        const auto horizontal = std::hypot(err.position(0), err.position(1));
        if ((err.time >= 20.) && (err.time <= 30.)) {
          worst = std::max(worst, horizontal);
          // The filter knows it is drifting
          CHECK(horizontal < 3. * std::hypot(err.position_std(0), err.position_std(1)));
        }
        if (err.time > 35.) {
          CHECK(horizontal < 1.);
        }
      });
  CHECK(worst > 0.);
  CHECK(worst < 10.);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("GNSS corrects the estimate after a gap in IMU data", "[ekf][estimator]") {
  // 4 s without any sample, in a turn: heading is then 45 deg out and position 40 m. GNSS is
  // rejected by the gates until the reset timeout, counted from the last fusion, resets to it. The
  // antenna is far from the IMU, which the resets must allow for.
  auto sim = ekf::SimulationConfig{};
  sim.antenna = Vec3{ 3., 1., -2. };
  const auto config = ekf::test::matchingConfig(sim);
  const auto recovered = 24. + config.reset_timeout.count();
  const auto est = fly(sim, config, 50., { .imu_outage_start = 20., .imu_outage_end = 24. },
                       [recovered](const Errors& err) {
                         if (err.time > recovered) {
                           CHECK(std::hypot(err.attitude(0), err.attitude(1)) < 1. * DEG);
                           CHECK(std::fabs(err.attitude(2)) < 1. * DEG);
                           CHECK(linalg::norm(err.velocity) < 0.3);
                           CHECK(std::hypot(err.position(0), err.position(1)) < 1.);
                         }
                       });
  // Velocity, rejected first, resets position too. That sample's position is then not fused as
  // well: it would count twice. Every other GNSS sample is either fused or rejected for both.
  const auto& status = est.status();
  CHECK(status.gnss_velocity.resets > 0);
  CHECK(status.gnss_position.resets == 0);
  CHECK(status.gnss_heading.resets > 0);
  REQUIRE(status.numerical_failures == 0);
  CHECK(status.gnss_position.fused + status.gnss_position.rejected ==
        status.gnss_velocity.fused + status.gnss_velocity.rejected - status.gnss_velocity.resets);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("The magnetometer corrects heading after a gap in IMU data, without GNSS",
          "[ekf][estimator]") {
  // Turning on the spot, as there is nothing to correct position. 8 s without any sample leaves
  // heading 90 deg out, and nothing but the magnetometer to correct it.
  auto sim = ekf::SimulationConfig{};
  sim.speed = 0.2;
  sim.turn_radius = 1.;
  sim.climb_amplitude = 0.;
  sim.mag_bias = Vec3{};
  for (const auto fusion : { ekf::MagFusion::Full, ekf::MagFusion::HeadingOnly }) {
    auto config = ekf::test::matchingConfig(sim);
    config.mag.fusion = fusion;
    auto worst = 0.;
    const auto est = fly(sim, config, 50.,
                         {
                             .gnss_heading = false,
                             .gnss_outage_start = 0.,
                             .gnss_outage_end = 50.,
                             .imu_outage_start = 20.,
                             .imu_outage_end = 28.,
                         },
                         [&worst](const Errors& err) {
                           if (err.time > 30.) {
                             worst = std::max(worst, std::fabs(err.attitude(2)));
                           }
                         });
    INFO("fusion mode " << static_cast<int>(fusion));
    CHECK(worst < 2. * DEG);
    CHECK(est.status().mag.resets == 1);
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A barometer recovers from a step in its reading", "[ekf][estimator]") {
  // A step, as from a door closing on a cabin, is rejected at first. After the reset timeout, once,
  // the height reference resets the altitude to itself. Any other source learns its offset again,
  // and the step must never reach the altitude.
  const auto sim = ekf::SimulationConfig{};
  for (const auto reference : { ekf::HeightReference::Baro, ekf::HeightReference::Gnss }) {
    auto config = ekf::test::matchingConfig(sim);
    config.height_reference = reference;
    auto worst = 0.;
    const auto est = fly(sim, config, 30., { .baro_step = 10., .baro_step_start = 15. },
                         [&worst](const Errors& err) {
                           if (err.time > 10.) {
                             worst = std::max(worst, std::fabs(err.position(2)));
                           }
                         });
    INFO("height reference " << static_cast<int>(reference));
    CHECK(est.status().baro.resets == 1);
    CHECK(est.status().baro.fusing);
    CHECK(((reference == ekf::HeightReference::Baro) || (worst < 1.)));
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Vertical velocity recovers from false accelerations, without GNSS", "[ekf][estimator]") {
  // Standing still, except that the accelerometer senses 2 g too much for a second, as it may if a
  // shake exceeds its range. The barometer alone must bring the 20 m/s this adds back to zero.
  auto sim_config = ekf::SimulationConfig{};
  sim_config.speed = 0.;
  sim_config.climb_amplitude = 0.;
  auto config = ekf::test::matchingConfig(sim_config);
  config.gnss.enabled = false;
  config.gnss_heading.enabled = false;
  auto sim = ekf::Simulator{ sim_config };
  auto estimator = ekf::Estimator::create(config);
  REQUIRE(estimator.has_value());

  auto fastest = 0.;
  auto time = 0.;
  while (time < 40.) {
    auto samples = sim.next();
    time = ekf::Seconds{ samples.imu.time - ekf::Simulator::startTime() }.count();
    if ((time >= 20.) && (time < 21.)) {
      samples.imu.delta_velocity =
          linalg::Vector3<ekf::Body>{ samples.imu.delta_velocity.coordinates() +
                                      Vec3{ 0., 0., -20. * samples.imu.delta_time.count() } };
    }
    samples.forEach([&estimator](const auto& sample) { estimator->push(sample); });
    if (const auto est = estimator->estimate()) {
      const auto speed = std::fabs(est->velocity.coordinates()(2));
      fastest = std::max(fastest, speed);
      REQUIRE(std::fabs(est->accel_bias.coordinates()(2)) <= config.imu.accel_bias_limit);
      if (time > 30.) {
        REQUIRE(speed < 0.5);
      }
    }
  }
  CHECK(fastest > 10.);  // the disturbance did what it should
  CHECK(estimator->status().baro.resets == 1);
  CHECK(estimator->status().baro.fusing);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A GNSS position jump resets position only", "[ekf][estimator]") {
  // Velocity keeps agreeing, and keeps fusing, while position is rejected. When position times out
  // it alone is reset: velocity keeps its estimate and its uncertainty.
  const auto sim = ekf::SimulationConfig{};
  const auto config = ekf::test::matchingConfig(sim);
  static constexpr auto JUMP_START = 20.;  // s
  auto velocity_std_before = 0.;
  auto velocity_std_after = 0.;
  const auto est = fly(sim, config, 35., { .gnss_jump = 50., .gnss_jump_start = JUMP_START },
                       [&](const Errors& err) {
                         const auto std = std::hypot(err.velocity_std(0), err.velocity_std(1));
                         if (err.time < JUMP_START) {
                           velocity_std_before = std;
                         } else {
                           velocity_std_after = std::max(velocity_std_after, std);
                         }
                       });
  const auto& status = est.status();
  CHECK(status.gnss_position.resets == 1);
  CHECK(status.gnss_velocity.resets == 0);
  CHECK(status.gnss_position.fusing);
  CHECK(velocity_std_after < 1.1 * velocity_std_before);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A heading-only magnetometer keeps a field disturbance out of tilt", "[ekf][estimator]") {
  // A field disturbance along body z, as from steel underfoot, in the banked turns. A full update
  // turns it into tilt; a heading-only one should not.
  // The offset is calibrated, as heading-only fusion needs.
  auto sim = ekf::SimulationConfig{};
  sim.mag_bias = Vec3{};
  const auto worst_tilt = [&sim](ekf::MagFusion fusion) {
    auto config = ekf::test::matchingConfig(sim);
    config.mag.fusion = fusion;
    auto worst = 0.;
    fly(sim, config, 50.,
        {
            .gnss_heading = false,
            .mag_disturbance = 4e-6,  // T, about a tenth of the Earth field
            .mag_disturbance_start = 20.,
            .mag_disturbance_end = 40.,
        },
        [&worst](const Errors& err) {
          if (err.time > 20.) {
            worst = std::max(worst, std::hypot(err.attitude(0), err.attitude(1)));
          }
        });
    return worst;
  };
  const auto full = worst_tilt(ekf::MagFusion::Full);
  const auto heading_only = worst_tilt(ekf::MagFusion::HeadingOnly);
  INFO("worst tilt: full " << full / DEG << " deg, heading-only " << heading_only / DEG << " deg");
  CHECK(heading_only < 0.75 * full);
  CHECK(heading_only < 1. * DEG);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
