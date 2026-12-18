//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/ekf/config.h"

#include <array>
#include <cmath>
#include <string_view>
#include <utility>

namespace grape::ekf {

namespace {

//-------------------------------------------------------------------------------------------------
auto isPositive(double value) -> bool {
  return std::isfinite(value) && (value > 0.);
}

//-------------------------------------------------------------------------------------------------
auto isNonNegative(double value) -> bool {
  return std::isfinite(value) && (value >= 0.);
}

}  // namespace

//-------------------------------------------------------------------------------------------------
auto validate(const Config& config) -> std::expected<Config, Error> {
  const auto& noise = config.process_noise;
  const auto& align = config.alignment;
  // Every quantity that must be strictly positive, with its name for the error message
  const auto positives = std::array{
    std::pair{ config.max_delay.count(), "max_delay" },
    std::pair{ config.reset_timeout.count(), "reset_timeout" },
    std::pair{ config.position_hold_std, "position_hold_std" },
    std::pair{ config.imu.filter_period.count(), "imu.filter_period" },
    std::pair{ config.imu.gyro_bias_limit, "imu.gyro_bias_limit" },
    std::pair{ config.imu.accel_bias_limit, "imu.accel_bias_limit" },
    std::pair{ noise.gyro_noise, "process_noise.gyro_noise" },
    std::pair{ noise.accel_noise, "process_noise.accel_noise" },
    std::pair{ align.duration.count(), "alignment.duration" },
    std::pair{ align.max_angular_rate, "alignment.max_angular_rate" },
    std::pair{ align.max_specific_force_error, "alignment.max_specific_force_error" },
    std::pair{ align.tilt_std, "alignment.tilt_std" },
    std::pair{ align.unknown_heading_std, "alignment.unknown_heading_std" },
    std::pair{ align.velocity_std, "alignment.velocity_std" },
    std::pair{ align.position_std, "alignment.position_std" },
    std::pair{ align.gyro_bias_std, "alignment.gyro_bias_std" },
    std::pair{ align.accel_bias_std, "alignment.accel_bias_std" },
    std::pair{ align.mag_field_std, "alignment.mag_field_std" },
    std::pair{ align.mag_bias_std, "alignment.mag_bias_std" },
    std::pair{ config.gnss.min_position_std, "gnss.min_position_std" },
    std::pair{ config.gnss.min_velocity_std, "gnss.min_velocity_std" },
    std::pair{ config.gnss.position_gate, "gnss.position_gate" },
    std::pair{ config.gnss.velocity_gate, "gnss.velocity_gate" },
    std::pair{ config.gnss.height_gate, "gnss.height_gate" },
    std::pair{ config.gnss_heading.min_std, "gnss_heading.min_std" },
    std::pair{ config.gnss_heading.gate, "gnss_heading.gate" },
    std::pair{ config.baro.noise, "baro.noise" },
    std::pair{ config.baro.gate, "baro.gate" },
    std::pair{ config.mag.noise, "mag.noise" },
    std::pair{ config.mag.gate, "mag.gate" },
    std::pair{ config.mag.declination_std, "mag.declination_std" },
  };
  for (const auto& [value, name] : positives) {
    if (!isPositive(value)) {
      return std::unexpected(Error{ { name, " must be positive and finite" } });
    }
  }
  const auto non_negatives = std::array{
    std::pair{ noise.gyro_bias_drift, "process_noise.gyro_bias_drift" },
    std::pair{ noise.accel_bias_drift, "process_noise.accel_bias_drift" },
    std::pair{ noise.mag_field_drift, "process_noise.mag_field_drift" },
    std::pair{ noise.mag_bias_drift, "process_noise.mag_bias_drift" },
    std::pair{ config.baro.offset_drift, "baro.offset_drift" },
    std::pair{ config.gnss.delay.count(), "gnss.delay" },
    std::pair{ config.gnss_heading.delay.count(), "gnss_heading.delay" },
    std::pair{ config.baro.delay.count(), "baro.delay" },
    std::pair{ config.mag.delay.count(), "mag.delay" },
  };
  for (const auto& [value, name] : non_negatives) {
    if (!isNonNegative(value)) {
      return std::unexpected(Error{ { name, " must be non-negative and finite" } });
    }
  }
  for (const auto delay :
       { config.gnss.delay, config.gnss_heading.delay, config.baro.delay, config.mag.delay }) {
    if (delay > config.max_delay) {
      return std::unexpected(Error{ { "a sensor delay exceeds max_delay" } });
    }
  }
  if (config.max_delay < config.imu.filter_period) {
    return std::unexpected(Error{ { "max_delay must be at least imu.filter_period" } });
  }
  const auto reference_enabled = (config.height_reference == HeightReference::Baro) ?
                                     config.baro.enabled :
                                     config.gnss.enabled;
  if (!reference_enabled) {
    return std::unexpected(Error{ { "height_reference names a disabled source" } });
  }
  if (config.gnss_heading.enabled) {
    const auto& baseline = config.gnss_heading.baseline.coordinates();
    static constexpr auto MIN_HORIZONTAL_BASELINE = 0.1;  // m
    if (std::hypot(baseline(0), baseline(1)) < MIN_HORIZONTAL_BASELINE) {
      return std::unexpected(
          Error{ { "gnss_heading.baseline must have a horizontal component of at least 0.1 m" } });
    }
  }
  return config;
}

}  // namespace grape::ekf
