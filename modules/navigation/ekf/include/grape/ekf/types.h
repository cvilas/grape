//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <chrono>
#include <cstdint>

#include "grape/ekf/so3.h"
#include "grape/linalg/frames.h"

namespace grape::ekf {

//=================================================================================================
// Coordinate frames and points used at the estimator's interface. See docs/design.md.
//
// The estimator knows nothing about sensor hardware. Drivers convert their readings into the
// sample structures below: SI units, body-frame vectors rotated into the IMU's body frame.
//
// Time stamps: the instant the sample was valid, as far as the driver knows it. Latency the
// driver cannot see (receiver processing, filtering) is removed by the per-sensor `delay` in
// Config, which is subtracted from the stamp. A driver that stamps the true measurement epoch
// (e.g. from a GNSS time pulse) sets that delay to zero.
//=================================================================================================

/// Local navigation frame: north-east-down, origin at the vehicle
struct Ned : linalg::Frame {};

/// Body frame: forward-right-down, origin at the IMU. Sensor readings must be rotated into this
/// frame before they are passed to the estimator.
struct Body : linalg::Frame {};

/// Phase centre of the GNSS antenna that reports position and velocity
struct PrimaryAntenna : linalg::PointTag {};

/// Phase centre of the second antenna of a dual-antenna (moving baseline) GNSS heading receiver
struct SecondaryAntenna : linalg::PointTag {};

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
/// so it has no coning correction within the interval (docs/ekf_primer.md, section 5.1).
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
  /// Read rates fast, as for coning (docs/ekf_primer.md, section 5.1).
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
                          //!< estimated.
};

//=================================================================================================
/// Magnetometer reading, calibrated for scale and soft iron and rotated into the body frame. The
/// remaining hard-iron offset is estimated.
struct MagSample {
  Timestamp time;               //!< Measurement epoch
  linalg::Vector3<Body> field;  //!< Magnetic flux density (T)
};

}  // namespace grape::ekf
