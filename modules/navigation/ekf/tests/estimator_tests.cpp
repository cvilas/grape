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
      static_cast<void>(estimator->push(poisoned(sample)));
    }
    static_cast<void>(estimator->push(sample));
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
  auto config = ekf::Config{};
  REQUIRE(ekf::Estimator::create(config).has_value());

  config.process_noise.gyro_noise = -1.;
  CHECK_FALSE(ekf::Estimator::create(config).has_value());

  config = ekf::Config{};
  config.baro.enabled = false;  // the default height reference
  CHECK_FALSE(ekf::Estimator::create(config).has_value());

  config = ekf::Config{};
  config.gnss.delay = ekf::Seconds{ 0.5 };  // beyond max_delay
  CHECK_FALSE(ekf::Estimator::create(config).has_value());

  config = ekf::Config{};
  config.gnss_heading.enabled = true;  // with a zero baseline
  CHECK_FALSE(ekf::Estimator::create(config).has_value());

  // Values that are not finite
  config = ekf::Config{};
  config.gnss_heading.enabled = true;
  config.gnss_heading.baseline =
      decltype(config.gnss_heading.baseline){ Vec3{ NOT_A_NUMBER, 1., 0. } };
  CHECK_FALSE(ekf::Estimator::create(config).has_value());

  config = ekf::Config{};
  config.gnss.antenna = decltype(config.gnss.antenna){ Vec3{ 0., NOT_A_NUMBER, 0. } };
  CHECK_FALSE(ekf::Estimator::create(config).has_value());

  config = ekf::Config{};
  config.mag.declination = std::numeric_limits<double>::infinity();
  CHECK_FALSE(ekf::Estimator::create(config).has_value());

  // A fix with no height
  config = ekf::Config{};
  config.gnss.min_fix = ekf::GnssFix::Fix2D;
  CHECK_FALSE(ekf::Estimator::create(config).has_value());

  // A GNSS accuracy limit that no fix can meet
  config = ekf::Config{};
  config.gnss.max_speed_accuracy = -1.;
  CHECK_FALSE(ekf::Estimator::create(config).has_value());

  // A horizon longer than the buffers can hold
  config = ekf::Config{};
  config.max_delay = ekf::Seconds{ 2. };
  config.imu.filter_period = ekf::Seconds{ 0.04 };
  CHECK_FALSE(ekf::Estimator::create(config).has_value());
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A source faster than the filter is fused, not overwritten", "[ekf][estimator]") {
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
TEST_CASE("The estimate follows every raw IMU sample, not only filter periods",
          "[ekf][estimator]") {
  // 400 Hz IMU, 100 Hz filter: three of every four raw samples do not complete a filter period
  const auto sim_config = ekf::SimulationConfig{};
  const auto config = ekf::test::matchingConfig(sim_config);
  REQUIRE(sim_config.imu_period < config.imu.filter_period);
  auto sim = ekf::Simulator{ sim_config };
  auto estimator = ekf::Estimator::create(config);
  REQUIRE(estimator.has_value());
  auto estimates = 0;
  auto behind = 0;
  while (ekf::Seconds{ sim.time() - ekf::Simulator::startTime() }.count() < 20.) {
    const auto samples = sim.next();
    if (samples.gnss) {
      estimator->push(*samples.gnss);
    }
    if (samples.gnss_heading) {
      estimator->push(*samples.gnss_heading);
    }
    if (samples.baro) {
      estimator->push(*samples.baro);
    }
    if (samples.mag) {
      estimator->push(*samples.mag);
    }
    static_cast<void>(estimator->push(samples.imu));
    if (const auto est = estimator->estimate()) {
      ++estimates;
      behind += (est->time == samples.imu.time) ? 0 : 1;
    }
  }
  CHECK(estimates > 1000);
  CHECK(behind == 0);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A repeated raw IMU sample is dropped", "[ekf][estimator]") {
  // 400 Hz IMU into a 100 Hz filter: a repeat would add its motion to a filter period twice, and
  // only the filter period's time would be checked. Every IMU sample is pushed twice to one
  // estimator: it must estimate exactly as one that saw each once.
  const auto sim_config = ekf::SimulationConfig{};
  const auto config = ekf::test::matchingConfig(sim_config);
  REQUIRE(sim_config.imu_period < config.imu.filter_period);
  auto sim = ekf::Simulator{ sim_config };
  auto once = ekf::Estimator::create(config);
  auto twice = ekf::Estimator::create(config);
  REQUIRE(once.has_value());
  REQUIRE(twice.has_value());
  const auto push = [&once, &twice](const auto& sample) {
    once->push(sample);
    twice->push(sample);
  };
  while (ekf::Seconds{ sim.time() - ekf::Simulator::startTime() }.count() < 20.) {
    const auto samples = sim.next();
    if (samples.gnss) {
      push(*samples.gnss);
    }
    if (samples.gnss_heading) {
      push(*samples.gnss_heading);
    }
    if (samples.baro) {
      push(*samples.baro);
    }
    if (samples.mag) {
      push(*samples.mag);
    }
    static_cast<void>(once->push(samples.imu));
    static_cast<void>(twice->push(samples.imu));
    CHECK_FALSE(twice->push(samples.imu));
  }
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
TEST_CASE("Samples with values that are not finite are dropped", "[ekf][estimator]") {
  const auto sim = ekf::SimulationConfig{};
  const auto est =
      fly(sim, ekf::test::matchingConfig(sim), 40., { .poisoned = true }, [](const Errors& err) {
        if (err.time > 20.) {
          CHECK(std::hypot(err.attitude(0), err.attitude(1)) < 1. * DEG);
          CHECK(std::fabs(err.attitude(2)) < 1. * DEG);
          CHECK(std::hypot(err.position(0), err.position(1)) < 1.);
        }
      });
  CHECK(est.status().numerical_failures == 0);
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
TEST_CASE("With all sensors, errors are small and consistent with the covariance",
          "[ekf][estimator]") {
  // With the barometer as height reference, altitude follows the barometer from a datum set by
  // the first GNSS fix. Absolute altitude carries that fix's error, a constant; the covariance
  // describes the error relative to the datum.
  const auto sim = ekf::SimulationConfig{};
  auto consistency = Consistency{};
  auto datum_error = std::optional<double>{};
  const auto est = fly(sim, ekf::test::matchingConfig(sim), 90., {}, [&](const Errors& err) {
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
  static_cast<void>(fly(sim, config, 2., { .gnss_heading = false }, [&](const Errors& err) {
    if (heading_std < 0.) {
      heading_std = err.attitude_std(2);
    }
  }));
  REQUIRE(heading_std > 0.);
  CHECK(heading_std > 0.9 * config.alignment.unknown_heading_std);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Magnetometer and declination give true heading without dual-antenna GNSS",
          "[ekf][estimator]") {
  const auto sim = ekf::SimulationConfig{};
  fly(sim, ekf::test::matchingConfig(sim), 60., { .gnss_heading = false }, [](const Errors& err) {
    if (err.time > 20.) {
      CHECK(std::fabs(err.attitude(2)) < 2. * DEG);
    }
  });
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
  fly(sim, ekf::test::matchingConfig(sim), 70.,
      { .gnss_outage_start = 40., .gnss_outage_end = 50. }, [&worst](const Errors& err) {
        const auto horizontal = std::hypot(err.position(0), err.position(1));
        if ((err.time >= 40.) && (err.time <= 50.)) {
          worst = std::max(worst, horizontal);
          // The filter knows it is drifting
          CHECK(horizontal < 3. * std::hypot(err.position_std(0), err.position_std(1)));
        }
        if (err.time > 55.) {
          CHECK(horizontal < 1.);
        }
      });
  CHECK(worst > 0.);
  CHECK(worst < 10.);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("GNSS corrects the estimate after a gap in IMU data", "[ekf][estimator]") {
  // 4 s without any sample, in a turn: heading is then 45 deg out and position 40 m. GNSS is
  // rejected by the gates until the reset timeout, counted from the last fusion, resets to it.
  const auto sim = ekf::SimulationConfig{};
  const auto config = ekf::test::matchingConfig(sim);
  const auto recovered = 44. + config.reset_timeout.count();
  const auto est = fly(sim, config, 80., { .imu_outage_start = 40., .imu_outage_end = 44. },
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
  CHECK(status.gnss_heading.resets > 0);
  REQUIRE(status.numerical_failures == 0);
  CHECK(status.gnss_position.fused + status.gnss_position.rejected ==
        status.gnss_velocity.fused + status.gnss_velocity.rejected - status.gnss_velocity.resets);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("GNSS can be the height reference, with the barometer offset estimated",
          "[ekf][estimator]") {
  const auto sim = ekf::SimulationConfig{};
  auto config = ekf::test::matchingConfig(sim);
  config.height_reference = ekf::HeightReference::Gnss;
  fly(sim, config, 60., {}, [](const Errors& err) {
    if (err.time > 10.) {
      CHECK(std::fabs(err.position(2)) < 1.);
    }
  });
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("The height reference recovers from a step in its reading", "[ekf][estimator]") {
  // A barometer step, as from a door closing on a cabin, is rejected at first. After the reset
  // timeout the altitude is reset to the barometer, once: the reset must remove the step from
  // the innovation, not carry it into the offset.
  const auto sim = ekf::SimulationConfig{};
  const auto config = ekf::test::matchingConfig(sim);
  REQUIRE(config.height_reference == ekf::HeightReference::Baro);
  const auto est = fly(sim, config, 60., { .baro_step = 20., .baro_step_start = 30. },
                       [](const Errors& /*err*/) {});
  CHECK(est.status().baro.resets == 1);
  CHECK(est.status().baro.fusing);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A GNSS position jump resets position only", "[ekf][estimator]") {
  // Velocity keeps agreeing, and keeps fusing, while position is rejected. When position times out
  // it alone is reset: velocity keeps its estimate and its uncertainty.
  const auto sim = ekf::SimulationConfig{};
  const auto config = ekf::test::matchingConfig(sim);
  static constexpr auto JUMP_START = 30.;  // s
  auto velocity_std_before = 0.;
  auto velocity_std_after = 0.;
  const auto est = fly(sim, config, 50., { .gnss_jump = 50., .gnss_jump_start = JUMP_START },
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
  // turns it into tilt; a heading-only one should not, and should cost nothing undisturbed.
  const auto sim = ekf::SimulationConfig{};
  const auto worst_tilt = [&sim](ekf::MagFusion fusion, double disturbance) {
    auto config = ekf::test::matchingConfig(sim);
    config.mag.fusion = fusion;
    auto worst = 0.;
    fly(sim, config, 70.,
        {
            .gnss_heading = false,
            .mag_disturbance = disturbance,
            .mag_disturbance_start = 30.,
            .mag_disturbance_end = 50.,
        },
        [&worst](const Errors& err) {
          if (err.time > 20.) {
            worst = std::max(worst, std::hypot(err.attitude(0), err.attitude(1)));
          }
        });
    return worst;
  };
  static constexpr auto DISTURBANCE = 4e-6;  // T, about a tenth of the Earth field
  const auto full = worst_tilt(ekf::MagFusion::Full, DISTURBANCE);
  const auto heading_only = worst_tilt(ekf::MagFusion::HeadingOnly, DISTURBANCE);
  INFO("worst tilt: full " << full / DEG << " deg, heading-only " << heading_only / DEG << " deg");
  CHECK(heading_only < 0.75 * full);
  CHECK(heading_only < 1. * DEG);
  CHECK(worst_tilt(ekf::MagFusion::HeadingOnly, 0.) < 0.7 * DEG);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
