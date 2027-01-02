//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <chrono>
#include <cstdint>

#include "grape/linalg/frames.h"
#include "grape/nav_interface/so3.h"
#include "grape/wall_clock.h"

namespace grape::nav_interface {

//=================================================================================================
// Data exchanged between sensor drivers, state estimators and their users. None of them needs to
// know the others: drivers convert their readings into the sample structures below, in SI units,
// with vectors rotated into the IMU's body frame.
//
// Time stamps: the instant the sample was valid, as far as the driver knows it. Latency the
// driver cannot see (receiver processing, filtering) is for the estimator to remove, such as with a
// configured delay per sensor: zero for a driver that stamps the true measurement epoch (e.g. from
// a GNSS time pulse).
//=================================================================================================

/// Local navigation frame: north-east-down, origin at the vehicle
struct Ned : linalg::Frame {};

/// Body frame: forward-right-down, origin at the IMU. Sensor readings must be rotated into this
/// frame.
struct Body : linalg::Frame {};

/// Monotonic time. On Linux, use the CLOCK_MONOTONIC instant at which a sample was valid.
using Timestamp = std::chrono::steady_clock::time_point;

/// Time interval in seconds
using Seconds = std::chrono::duration<double>;

//=================================================================================================
/// Geodetic position on the WGS-84 ellipsoid
struct Geodetic {
  double latitude{ 0. };   //!< Geodetic latitude (rad), in [-π/2, π/2]
  double longitude{ 0. };  //!< Longitude (rad), in [-π, π]
  double altitude{ 0. };   //!< Height above the ellipsoid (m)
};

//=================================================================================================
/// One IMU interval: integrated angular and linear motion over `delta_time` ending at `time`.
///
/// Integrated increments (rather than instantaneous rates) are what good IMU drivers produce: they
/// preserve the information lost between samples and allow coning compensation upstream. Use
/// fromRates() if the driver only reports rates: it assumes each rate constant over its interval,
/// so it has no coning correction within the interval (modules/navigation/ekf/docs/ekf_primer.md,
/// section 5.1).
struct ImuSample {
  Timestamp time;                        //!< End of the integration interval
  Seconds delta_time{ 0. };              //!< Integration interval (> 0)
  linalg::Vector3<Body> delta_angle;     //!< ∫ω dt (rad)
  linalg::Vector3<Body> delta_velocity;  //!< ∫f dt, f = specific force (m/s), resolved in the
                                         //!< body frame at the start of the interval

  /// @return Sample built from a rate gyro reading (rad/s) and an accelerometer reading (m/s²),
  /// assumed constant over the interval dt. The specific force turns with the body during the
  /// interval; resolved at the start, its integral is Exp(Δθ/2) f dt to second order. Δθ is as
  /// measured, gyro bias included: that tilts f by bias x dt / 2, 5 µg for 0.01 rad/s at 1 kHz.
  /// Read rates fast, as for coning.
  static auto fromRates(Timestamp time, Seconds dt, const linalg::Vector3<Body>& angular_rate,
                        const linalg::Vector3<Body>& specific_force) -> ImuSample {
    static constexpr auto HALF = 0.5;
    const auto delta_angle = angular_rate.coordinates() * dt.count();
    return {
      .time = time,
      .delta_time = dt,
      .delta_angle = linalg::Vector3<Body>{ delta_angle },
      .delta_velocity = linalg::Vector3<Body>{ expMatrix(delta_angle * HALF) *
                                               specific_force.coordinates() * dt.count() },
    };
  }
};

//=================================================================================================
/// GNSS fix quality, in increasing order of quality
enum class GnssFix : std::uint8_t { None, Fix2D, Fix3D, RtkFloat, RtkFixed };

//=================================================================================================
/// GNSS position and velocity of the primary antenna
struct GnssSample {
  Timestamp time;                    //!< Measurement epoch
  GnssFix fix{ GnssFix::None };      //!< Fix type
  Geodetic position;                 //!< Antenna position
  linalg::Vector3<Ned> velocity;     //!< Antenna velocity (m/s)
  double horizontal_accuracy{ 0. };  //!< 1σ horizontal position accuracy (m)
  double vertical_accuracy{ 0. };    //!< 1σ vertical position accuracy (m)
  double speed_accuracy{ 0. };       //!< 1σ accuracy of each velocity component (m/s)
};

//=================================================================================================
/// Heading from a dual-antenna (moving baseline) GNSS receiver: the azimuth of the vector from the
/// primary to the secondary antenna
struct GnssHeadingSample {
  Timestamp time;         //!< Measurement epoch
  double heading{ 0. };   //!< Azimuth of the baseline, clockwise from true north (rad)
  double accuracy{ 0. };  //!< 1σ accuracy (rad)
};

//=================================================================================================
/// Barometric altitude
struct BaroSample {
  Timestamp time;         //!< Measurement epoch
  double altitude{ 0. };  //!< Pressure altitude (m). Its offset from ellipsoidal height is
                          //!< for the estimator to find.
};

//=================================================================================================
/// Magnetometer reading, calibrated for scale and soft iron and rotated into the body frame. The
/// remaining hard-iron offset is for the estimator to find.
struct MagSample {
  Timestamp time;               //!< Measurement epoch
  linalg::Vector3<Body> field;  //!< Magnetic flux density (T)
};

//=================================================================================================
/// The navigation solution at the time of the newest IMU sample
struct Estimate {
  Timestamp time;                        //!< Time of validity
  WallClock::TimePoint utc_time;         //!< The same in UTC, set when published. It jumps when the
                                         //!< system clock is set: measure intervals with `time`.
  linalg::Rotation<Ned, Body> attitude;  //!< C_nb: re-expresses body vectors in NED
  linalg::Vector3<Ned> velocity;         //!< Velocity of the IMU (m/s)
  Geodetic position;                     //!< Position of the IMU
  linalg::Vector3<Body> gyro_bias;       //!< Estimated gyro bias (rad/s)
  linalg::Vector3<Body> accel_bias;      //!< Estimated accelerometer bias (m/s²)
  // Uncertainty at the newest fused measurement, which may be older than `time`
  linalg::Vector3<Ned> attitude_std;  //!< 1σ roll-, pitch- and heading-axis errors (rad)
  linalg::Vector3<Ned> velocity_std;  //!< 1σ velocity error (m/s)
  linalg::Vector3<Ned> position_std;  //!< 1σ position error (m)
};

}  // namespace grape::nav_interface
