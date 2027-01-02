//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <numbers>
#include <type_traits>

#include "grape/error.h"
#include "grape/rpi/sense_hat/i2c_bus.h"

namespace grape::rpi::sense_hat {

/// Raw 3-axis sample
template <typename T>
struct Vec3 {
  T x{};
  T y{};
  T z{};
  constexpr auto operator==(const Vec3&) const -> bool = default;
};

/// Raw IMU sample
struct ImuSample {
  std::chrono::steady_clock::time_point timestamp;  //!< Time of reading
  Vec3<std::int16_t> gyro{};                        //!< Raw gyroscope counts
  Vec3<std::int16_t> accel{};                       //!< Raw accelerometer counts
  Vec3<std::int16_t> mag{};                         //!< Raw magnetometer counts
  bool inertial_updated{ false };  //!< True if gyro or accel differ from the previous sample
  bool mag_updated{ false };       //!< True if mag differs from the previous sample
};

static_assert(std::is_trivially_copyable_v<ImuSample>);

//=================================================================================================
/// Interface to the inertial measurement unit in the Sense HAT v2
///
class InertialSensor {
public:
  /// SI units per count. The gyroscope and accelerometer have their widest ranges: a hard shake
  /// exceeds narrower ones, and clipped readings topple an attitude estimate.
  static constexpr auto GYRO_SCALE = 70e-3 * std::numbers::pi / 180.;  //!< rad/s, ±2000 dps
  static constexpr auto ACCEL_SCALE = 0.732e-3 * 9.80665;              //!< m/s², ±16 g
  static constexpr auto MAG_SCALE = 0.14e-7;                           //!< T, ±4 gauss

  struct Config {
    std::filesystem::path i2c_bus{ "/dev/i2c-1" };
  };

  explicit InertialSensor(const Config& config);

  /// Reads the latest sample. Call at about 500 Hz:
  /// - Gyroscope and accelerometer update at 476 Hz, so some samples repeat.
  /// - Magnetometer updates at 80 Hz, and is read on every 6th call.
  [[nodiscard]] auto read() -> std::expected<ImuSample, Error>;

  ~InertialSensor();
  InertialSensor(const InertialSensor&) = delete;
  InertialSensor(InertialSensor&&) = delete;
  auto operator=(const InertialSensor&) = delete;
  auto operator=(InertialSensor&&) = delete;

private:
  I2CBus bus_;
  std::uint64_t tick_{ 0 };
  ImuSample last_sample_{};
};

}  // namespace grape::rpi::sense_hat
