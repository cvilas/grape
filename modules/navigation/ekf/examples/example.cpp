//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <format>
#include <numbers>
#include <print>
#include <string>

#include "grape/conio/program_options.h"
#include "grape/ekf/config.h"
#include "grape/ekf/estimator.h"
#include "grape/ekf/geodesy.h"
#include "grape/ekf/simulation.h"
#include "grape/exception.h"
#include "grape/script/script.h"
#include "grape/utils/file_system.h"

//=================================================================================================
// Runs the estimator on a simulated flight with IMU, GNSS (position, velocity and dual-antenna
// heading), barometer and magnetometer, and prints its errors against truth next to its own 1σ
// uncertainty. A consistent filter shows errors mostly within 1σ, nearly always within 3σ.
//
// This is how the estimator is used with real sensors too: read a Config, then push samples as
// they arrive. Only the source of the samples changes.
//
// The configuration comes from a script, by default config/ekf.lua, which matches the simulated
// sensors. Edit a copy and pass it with --config to see the effect of tuning without rebuilding:
//   grape_ekf_example --config=my_ekf.lua
//=================================================================================================

namespace {

namespace ekf = grape::ekf;

//-------------------------------------------------------------------------------------------------
/// @return Estimator configuration read from a script, searched for in the standard locations
auto loadConfig(const std::string& file_name) -> ekf::Config {
  const auto path = grape::utils::resolveFilePath(file_name);
  if (!path) {
    grape::panic(std::format("Could not find config file '{}'", file_name));
  }
  std::println("Using config file '{}'", path->string());
  const auto script = grape::script::ConfigScript(*path);
  return ekf::Config::fromConfig(script.table());
}

//-------------------------------------------------------------------------------------------------
void printHeader() {
  std::println("{:>6} {:>17} {:>15} {:>15} {:>15} {:>15}", "t (s)", "roll/pitch (deg)",
               "heading (deg)", "vel (m/s)", "horiz pos (m)", "alt (m)");
  std::println("{:>6} {:>17} {:>15} {:>15} {:>15} {:>15}", "", "error  1σ", "error  1σ",
               "error  1σ", "error  1σ", "error  1σ");
}

//-------------------------------------------------------------------------------------------------
void printRow(double time, const ekf::Estimate& est, const ekf::Truth& truth) {
  using ekf::Vec3;
  static constexpr auto DEG = 180. / std::numbers::pi;
  // Attitude error as a rotation vector in NED: C_true = Exp(δθ) C_est
  const auto c_est = est.attitude.matrix();
  const auto d_theta = ekf::logQuaternion(
      grape::linalg::Quaterniond::fromMatrix(truth.attitude * grape::linalg::transpose(c_est)));
  const auto& att_std = est.attitude_std.coordinates();
  const auto& vel_std = est.velocity_std.coordinates();
  const auto& pos_std = est.position_std.coordinates();
  const auto vel_err = truth.velocity - est.velocity.coordinates();
  const auto pos_err = ekf::displacementNed(est.position, truth.position);
  std::println("{:6.1f} {:8.3f} {:7.3f}  {:7.3f} {:6.3f}  {:7.3f} {:6.3f}  {:7.3f} {:6.3f}  "
               "{:7.3f} {:6.3f}",
               time, std::hypot(d_theta(0), d_theta(1)) * DEG,
               std::hypot(att_std(0), att_std(1)) * DEG, d_theta(2) * DEG, att_std(2) * DEG,
               grape::linalg::norm(vel_err), grape::linalg::norm(vel_std),
               std::hypot(pos_err(0), pos_err(1)), std::hypot(pos_std(0), pos_std(1)), -pos_err(2),
               pos_std(2));
}

//-------------------------------------------------------------------------------------------------
void printBiases(const ekf::Estimator& estimator, const ekf::SimulationConfig& sim) {
  static constexpr auto MILLI = 1e3;
  static constexpr auto MICRO = 1e6;
  const auto& state = estimator.state();
  std::println("\nBias estimates (truth):");
  std::println("  gyro  (mrad/s): {:7.3f} {:7.3f} {:7.3f}   ({:7.3f} {:7.3f} {:7.3f})",
               state.gyro_bias(0) * MILLI, state.gyro_bias(1) * MILLI, state.gyro_bias(2) * MILLI,
               sim.gyro_bias(0) * MILLI, sim.gyro_bias(1) * MILLI, sim.gyro_bias(2) * MILLI);
  std::println("  accel (m/s²):   {:7.3f} {:7.3f} {:7.3f}   ({:7.3f} {:7.3f} {:7.3f})",
               state.accel_bias(0), state.accel_bias(1), state.accel_bias(2), sim.accel_bias(0),
               sim.accel_bias(1), sim.accel_bias(2));
  std::println("  mag   (µT):     {:7.3f} {:7.3f} {:7.3f}   ({:7.3f} {:7.3f} {:7.3f})",
               state.mag_bias(0) * MICRO, state.mag_bias(1) * MICRO, state.mag_bias(2) * MICRO,
               sim.mag_bias(0) * MICRO, sim.mag_bias(1) * MICRO, sim.mag_bias(2) * MICRO);
}

//-------------------------------------------------------------------------------------------------
void printStatus(const ekf::Status& status) {
  const auto print = [](const char* name, const ekf::AidStatus& aid) {
    std::println("  {:14} fused {:6}  rejected {:4}  resets {:2}", name, aid.fused, aid.rejected,
                 aid.resets);
  };
  std::println("\nAiding:");
  print("GNSS position", status.gnss_position);
  print("GNSS velocity", status.gnss_velocity);
  print("GNSS height", status.gnss_height);
  print("GNSS heading", status.gnss_heading);
  print("barometer", status.baro);
  print("magnetometer", status.mag);
  std::println("  numerical failures: {}", status.numerical_failures);
}

}  // namespace

//-------------------------------------------------------------------------------------------------
auto main(int argc, const char* argv[]) -> int {
  try {
    const auto args =
        grape::conio::ProgramDescription("Runs the estimator on a simulated flight")
            .declareOption<std::string>("config", "Estimator configuration file", "ekf/ekf.lua")
            .parse(argc, argv);
    static constexpr auto DURATION = std::chrono::seconds{ 120 };
    static constexpr auto PRINT_PERIOD = std::chrono::seconds{ 5 };

    const auto config = loadConfig(args.get<std::string>("config"));
    const auto sim_config = ekf::SimulationConfig{};
    auto sim = ekf::Simulator{ sim_config };
    auto estimator = ekf::Estimator::create(config);
    if (!estimator) {
      std::println("Invalid configuration: {}", estimator.error().message());
      return EXIT_FAILURE;
    }

    printHeader();
    auto next_print = ekf::Simulator::startTime() + PRINT_PERIOD;
    while (sim.time() < ekf::Simulator::startTime() + DURATION) {
      const auto samples = sim.next();
      // Aiding samples first: they are buffered until the delayed fusion horizon reaches them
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

      const auto estimate = estimator->estimate();
      if (estimate && (estimate->time >= next_print)) {
        next_print += PRINT_PERIOD;
        const auto elapsed = ekf::Seconds{ estimate->time - ekf::Simulator::startTime() };
        printRow(elapsed.count(), *estimate, sim.truth(estimate->time));
      }
    }
    printBiases(*estimator, sim_config);
    printStatus(estimator->status());
    return EXIT_SUCCESS;
  } catch (...) {
    grape::Exception::print();
    return EXIT_FAILURE;
  }
}
