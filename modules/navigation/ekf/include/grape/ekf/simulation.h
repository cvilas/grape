//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <cstdint>
#include <optional>
#include <random>

#include "grape/ekf/types.h"

namespace grape::ekf {

//=================================================================================================
// A sensor simulator for testing and learning. Not used by the estimator.
//
// The vehicle sits still, then accelerates smoothly into a coordinated horizontal turn of fixed
// radius while its altitude oscillates. Truth is an analytic function of time, so every sensor is
// sampled from the same trajectory without integration error. The IMU senses Earth rotation,
// transport rate, Coriolis acceleration and normal gravity, exactly as the estimator models them.
//=================================================================================================

// Defaults describe a small multirotor with consumer sensors
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

/// Trajectory and sensor parameters
struct SimulationConfig {
  std::uint64_t seed{ 1 };  //!< Random number generator seed

  // Trajectory
  Geodetic origin{ .latitude = 0.8988, .longitude = -0.0026, .altitude = 60. };  //!< Start point
  double initial_yaw{ 0.3 };     //!< Heading while still (rad)
  Seconds still_time{ 5. };      //!< Time spent still before moving
  Seconds ramp_time{ 10. };      //!< Time to reach full speed
  double speed{ 10. };           //!< Full speed (m/s)
  double turn_radius{ 50. };     //!< Radius of the circle (m)
  double climb_amplitude{ 5. };  //!< Altitude oscillation amplitude (m)
  Seconds climb_period{ 40. };   //!< Altitude oscillation period

  // IMU
  Seconds imu_period{ 0.0025 };          //!< 400 Hz
  double gyro_noise{ 1e-3 };             //!< Angle random walk (rad/s/√Hz)
  double accel_noise{ 2e-2 };            //!< Velocity random walk (m/s²/√Hz)
  Vec3 gyro_bias{ 3e-3, -2e-3, 1e-3 };   //!< Constant gyro bias (rad/s)
  Vec3 accel_bias{ 0.05, -0.03, 0.08 };  //!< Constant accelerometer bias (m/s²)

  // GNSS
  Seconds gnss_period{ 0.1 };       //!< 10 Hz
  Seconds gnss_delay{ 0.1 };        //!< Latency between measurement epoch and time stamp
  Vec3 antenna{ 0.1, 0., -0.2 };    //!< Primary antenna position in body (m)
  double gnss_position_std{ 0.5 };  //!< Horizontal (m)
  double gnss_height_std{ 1. };     //!< Vertical (m)
  double gnss_velocity_std{ 0.1 };  //!< Per axis (m/s)
  Vec3 baseline{ 0., 1., 0. };      //!< Primary to secondary antenna in body (m)
  double gnss_heading_std{ 0.01 };  //!< (rad)

  // Barometer
  Seconds baro_period{ 0.04 };  //!< 25 Hz
  double baro_offset{ 12. };    //!< Pressure altitude minus ellipsoidal height (m)
  double baro_noise{ 0.3 };     //!< (m)

  // Magnetometer
  Seconds mag_period{ 0.02 };                   //!< 50 Hz
  Vec3 earth_field{ 1.75e-5, -4e-7, 4.55e-5 };  //!< NED (T); southern England
  Vec3 mag_bias{ 2e-6, -1e-6, 3e-6 };           //!< Hard-iron offset in body (T)
  double mag_noise{ 5e-7 };                     //!< Per axis (T)
};

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

/// Vehicle state at one instant
struct Truth {
  Timestamp time;
  Mat3 attitude;        //!< C_nb
  Vec3 velocity;        //!< NED (m/s)
  Geodetic position;    //!< IMU position
  Vec3 body_rate;       //!< ω_nb^b: rotation relative to NED (rad/s)
  Vec3 angular_rate;    //!< ω_ib^b: what an ideal gyro senses (rad/s)
  Vec3 specific_force;  //!< f^b: what an ideal accelerometer senses (m/s²)
};

/// Samples produced in one IMU period. Aiding samples carry their latency in their time stamp.
struct SimulatedSamples {
  /// Calls fn() with each sample, in the order to push them to an estimator: the IMU's last, as it
  /// moves the fusion horizon past the others
  void forEach(const auto& fn) const {
    const auto call = [&fn](const auto& sample) {
      if (sample) {
        fn(*sample);
      }
    };
    call(gnss);
    call(gnss_heading);
    call(baro);
    call(mag);
    fn(imu);
  }

  ImuSample imu;
  std::optional<GnssSample> gnss;
  std::optional<GnssHeadingSample> gnss_heading;
  std::optional<BaroSample> baro;
  std::optional<MagSample> mag;
};

//=================================================================================================
/// Generates truth and noisy sensor samples along the trajectory in SimulationConfig
class Simulator {
public:
  explicit Simulator(const SimulationConfig& config);

  /// @return Truth at any time
  [[nodiscard]] auto truth(Timestamp time) const -> Truth;

  /// Advances by one IMU period
  /// @return The samples due in that period
  auto next() -> SimulatedSamples;

  /// @return Time of the last sample returned by next()
  [[nodiscard]] auto time() const -> Timestamp;

  /// @return The time the trajectory starts
  [[nodiscard]] static constexpr auto startTime() -> Timestamp {
    return Timestamp{ std::chrono::seconds{ 1 } };
  }

private:
  [[nodiscard]] auto due(Seconds period) const -> bool;
  [[nodiscard]] auto gaussian(double std_dev) -> double;
  [[nodiscard]] auto gaussian3(double std_dev) -> Vec3;

  SimulationConfig config_;
  Timestamp::duration imu_period_;
  std::uint64_t tick_{ 0 };
  std::mt19937_64 rng_;
};

}  // namespace grape::ekf
