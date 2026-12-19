//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/ekf/config.h"

#include <array>
#include <cmath>
#include <exception>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "grape/exception.h"
#include "grape/utils/enums.h"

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

//=================================================================================================
// Readers for the value types the script module does not parse itself

using script::ConfigTable;

//-------------------------------------------------------------------------------------------------
auto readSeconds(const ConfigTable& table, const std::string& key) -> Seconds {
  return Seconds{ table.readOrThrow<double>(key) };
}

//-------------------------------------------------------------------------------------------------
/// Enumerations are written as the enumerator's name, e.g. fusion = "HeadingOnly"
template <typename Enum>
auto readEnum(const ConfigTable& table, const std::string& key) -> Enum {
  const auto name = table.readOrThrow<std::string>(key);
  const auto value = enums::cast<Enum>(name);
  if (!value) {
    panic(std::format("Error reading {}: '{}' is not a valid value", key, name));
  }
  return *value;
}

//-------------------------------------------------------------------------------------------------
/// Displacements are written as an array of three coordinates, e.g. antenna = { 0.1, 0, -0.2 }
template <typename Displacement>
auto readDisplacement(const ConfigTable& table, const std::string& key) -> Displacement {
  static constexpr auto SIZE = 3UZ;
  const auto array = table.readOrThrow<ConfigTable>(key);
  if (array.size() != SIZE) {
    panic(std::format("Error reading {}: expected 3 coordinates, got {}", key, array.size()));
  }
  return Displacement{
    array.readOrThrow<double>(0),
    array.readOrThrow<double>(1),
    array.readOrThrow<double>(2),
  };
}

//-------------------------------------------------------------------------------------------------
/// Optional values may be left out of the script, or set to nil
auto readOptional(const ConfigTable& table, const std::string& key) -> std::optional<double> {
  const auto value = table.read<double>(key);
  if (value) {
    return *value;
  }
  if (value.error() == ConfigTable::Error::NotFound) {
    return std::nullopt;
  }
  panic(std::format("Error reading {}: {}", key, script::toString(value.error())));
}

//-------------------------------------------------------------------------------------------------
/// Reads a nested table into a structure. Errors name the table: many tables share key names.
template <typename T>
auto readTable(const ConfigTable& table, const std::string& key) {
  try {
    return T::fromConfig(table.readOrThrow<ConfigTable>(key));
  } catch (const std::exception& ex) {
    panic(std::format("In {}: {}", key, ex.what()));
  }
}

//-------------------------------------------------------------------------------------------------
/// ProcessNoise belongs to the propagation model, which does not depend on scripts: its factory
/// lives here instead
struct ProcessNoiseTable {
  [[nodiscard]] static auto fromConfig(const ConfigTable& table) -> ProcessNoise {
    return {
      .gyro_noise = table.readOrThrow<double>("gyro_noise"),
      .accel_noise = table.readOrThrow<double>("accel_noise"),
      .gyro_bias_drift = table.readOrThrow<double>("gyro_bias_drift"),
      .accel_bias_drift = table.readOrThrow<double>("accel_bias_drift"),
      .mag_field_drift = table.readOrThrow<double>("mag_field_drift"),
      .mag_bias_drift = table.readOrThrow<double>("mag_bias_drift"),
    };
  }
};

}  // namespace

//-------------------------------------------------------------------------------------------------
auto AlignmentConfig::fromConfig(const script::ConfigTable& table) -> AlignmentConfig {
  return {
    .duration = readSeconds(table, "duration"),
    .max_angular_rate = table.readOrThrow<double>("max_angular_rate"),
    .max_specific_force_error = table.readOrThrow<double>("max_specific_force_error"),
    .tilt_std = table.readOrThrow<double>("tilt_std"),
    .unknown_heading_std = table.readOrThrow<double>("unknown_heading_std"),
    .velocity_std = table.readOrThrow<double>("velocity_std"),
    .position_std = table.readOrThrow<double>("position_std"),
    .gyro_bias_std = table.readOrThrow<double>("gyro_bias_std"),
    .accel_bias_std = table.readOrThrow<double>("accel_bias_std"),
    .mag_field_std = table.readOrThrow<double>("mag_field_std"),
    .mag_bias_std = table.readOrThrow<double>("mag_bias_std"),
  };
}

//-------------------------------------------------------------------------------------------------
auto ImuConfig::fromConfig(const script::ConfigTable& table) -> ImuConfig {
  return {
    .filter_period = readSeconds(table, "filter_period"),
    .gyro_bias_limit = table.readOrThrow<double>("gyro_bias_limit"),
    .accel_bias_limit = table.readOrThrow<double>("accel_bias_limit"),
  };
}

//-------------------------------------------------------------------------------------------------
auto GnssConfig::fromConfig(const script::ConfigTable& table) -> GnssConfig {
  return {
    .enabled = table.readOrThrow<bool>("enabled"),
    .delay = readSeconds(table, "delay"),
    .antenna = readDisplacement<decltype(GnssConfig::antenna)>(table, "antenna"),
    .min_fix = readEnum<GnssFix>(table, "min_fix"),
    .max_horizontal_accuracy = table.readOrThrow<double>("max_horizontal_accuracy"),
    .max_vertical_accuracy = table.readOrThrow<double>("max_vertical_accuracy"),
    .max_speed_accuracy = table.readOrThrow<double>("max_speed_accuracy"),
    .min_position_std = table.readOrThrow<double>("min_position_std"),
    .min_velocity_std = table.readOrThrow<double>("min_velocity_std"),
    .position_gate = table.readOrThrow<double>("position_gate"),
    .velocity_gate = table.readOrThrow<double>("velocity_gate"),
    .height_gate = table.readOrThrow<double>("height_gate"),
  };
}

//-------------------------------------------------------------------------------------------------
auto GnssHeadingConfig::fromConfig(const script::ConfigTable& table) -> GnssHeadingConfig {
  return {
    .enabled = table.readOrThrow<bool>("enabled"),
    .delay = readSeconds(table, "delay"),
    .baseline = readDisplacement<decltype(GnssHeadingConfig::baseline)>(table, "baseline"),
    .min_std = table.readOrThrow<double>("min_std"),
    .gate = table.readOrThrow<double>("gate"),
  };
}

//-------------------------------------------------------------------------------------------------
auto BaroConfig::fromConfig(const script::ConfigTable& table) -> BaroConfig {
  return {
    .enabled = table.readOrThrow<bool>("enabled"),
    .delay = readSeconds(table, "delay"),
    .noise = table.readOrThrow<double>("noise"),
    .gate = table.readOrThrow<double>("gate"),
    .offset_drift = table.readOrThrow<double>("offset_drift"),
  };
}

//-------------------------------------------------------------------------------------------------
auto MagConfig::fromConfig(const script::ConfigTable& table) -> MagConfig {
  return {
    .fusion = readEnum<MagFusion>(table, "fusion"),
    .delay = readSeconds(table, "delay"),
    .noise = table.readOrThrow<double>("noise"),
    .gate = table.readOrThrow<double>("gate"),
    .declination = readOptional(table, "declination"),
    .declination_std = table.readOrThrow<double>("declination_std"),
  };
}

//-------------------------------------------------------------------------------------------------
auto Config::fromConfig(const script::ConfigTable& table) -> Config {
  auto config = validate({
      .max_delay = readSeconds(table, "max_delay"),
      .reset_timeout = readSeconds(table, "reset_timeout"),
      .position_hold_std = table.readOrThrow<double>("position_hold_std"),
      .height_reference = readEnum<HeightReference>(table, "height_reference"),
      .process_noise = readTable<ProcessNoiseTable>(table, "process_noise"),
      .imu = readTable<ImuConfig>(table, "imu"),
      .alignment = readTable<AlignmentConfig>(table, "alignment"),
      .gnss = readTable<GnssConfig>(table, "gnss"),
      .gnss_heading = readTable<GnssHeadingConfig>(table, "gnss_heading"),
      .baro = readTable<BaroConfig>(table, "baro"),
      .mag = readTable<MagConfig>(table, "mag"),
  });
  if (!config) {
    panic(std::format("Invalid configuration: {}", config.error().message()));
  }
  return std::move(config).value();
}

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
    std::pair{ config.gnss.max_horizontal_accuracy, "gnss.max_horizontal_accuracy" },
    std::pair{ config.gnss.max_vertical_accuracy, "gnss.max_vertical_accuracy" },
    std::pair{ config.gnss.max_speed_accuracy, "gnss.max_speed_accuracy" },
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
      return std::unexpected(Error{ name, " must be positive and finite" });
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
  // A 2D fix measures no height, but every GNSS sample is fused, and the first sets the altitude
  if (config.gnss.min_fix < GnssFix::Fix3D) {
    return std::unexpected(Error{ "gnss.min_fix must be Fix3D or better" });
  }
  for (const auto& [value, name] : non_negatives) {
    if (!isNonNegative(value)) {
      return std::unexpected(Error{ name, " must be non-negative and finite" });
    }
  }
  for (const auto delay :
       { config.gnss.delay, config.gnss_heading.delay, config.baro.delay, config.mag.delay }) {
    if (delay > config.max_delay) {
      return std::unexpected(Error{ "a sensor delay exceeds max_delay" });
    }
  }
  if (config.max_delay < config.imu.filter_period) {
    return std::unexpected(Error{ "max_delay must be at least imu.filter_period" });
  }
  const auto reference_enabled = (config.height_reference == HeightReference::Baro) ?
                                     config.baro.enabled :
                                     config.gnss.enabled;
  if (!reference_enabled) {
    return std::unexpected(Error{ "height_reference names a disabled source" });
  }
  if (!linalg::detail::isFinite(config.gnss.antenna.coordinates())) {
    return std::unexpected(Error{ "gnss.antenna must be finite" });
  }
  if (config.mag.declination && !std::isfinite(*config.mag.declination)) {
    return std::unexpected(Error{ "mag.declination must be finite" });
  }
  if (config.gnss_heading.enabled) {
    const auto& baseline = config.gnss_heading.baseline.coordinates();
    static constexpr auto MIN_HORIZONTAL_BASELINE = 0.1;  // m
    if (!linalg::detail::isFinite(baseline) ||
        !(std::hypot(baseline(0), baseline(1)) >= MIN_HORIZONTAL_BASELINE)) {
      return std::unexpected(
          Error{ "gnss_heading.baseline must have a horizontal component of at least 0.1 m" });
    }
  }
  return config;
}

}  // namespace grape::ekf
