//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#pragma once

#include <cstdint>

#include "grape/nav_interface/types.h"
#include "grape/rpi/sense_hat/inertial_sensor.h"

//=================================================================================================
// Conversions from raw LSM9DS1 counts to SI units in the body frame of grape/nav_interface/types.h.
//
// Body axes (forward-right-down) are the accelerometer's x, its y, and into the board. Seen from
// above the LEDs, the chip's axes are (datasheet figure 1):
// - Accelerometer and gyroscope: x forward, y right, z up. Left-handed: z changes sign.
// - Magnetometer: x backward, y right, z up. x and z change sign.
//=================================================================================================

namespace grape::rpi::sense_hat {

using Counts = Vec3<std::int16_t>;
using BodyVector = linalg::Vector3<nav_interface::Body>;

/// @return Angular rate (rad/s)
[[nodiscard]] constexpr auto angularRate(const Counts& raw) -> BodyVector {
  constexpr auto SCALE = InertialSensor::GYRO_SCALE;
  return BodyVector{ raw.x * SCALE, raw.y * SCALE, -raw.z * SCALE };
}

/// @return Specific force (m/s²)
[[nodiscard]] constexpr auto specificForce(const Counts& raw) -> BodyVector {
  constexpr auto SCALE = InertialSensor::ACCEL_SCALE;
  return BodyVector{ raw.x * SCALE, raw.y * SCALE, -raw.z * SCALE };
}

/// @return Magnetic flux density (T)
[[nodiscard]] constexpr auto magneticField(const Counts& raw) -> BodyVector {
  constexpr auto SCALE = InertialSensor::MAG_SCALE;
  return BodyVector{ -raw.x * SCALE, raw.y * SCALE, -raw.z * SCALE };
}

}  // namespace grape::rpi::sense_hat
