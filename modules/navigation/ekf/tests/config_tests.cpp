//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>

#include "catch2/catch_approx.hpp"
#include "catch2/catch_test_macros.hpp"
#include "catch2/matchers/catch_matchers_string.hpp"
#include "grape/ekf/config.h"
#include "grape/ekf/simulation.h"
#include "grape/exception.h"
#include "grape/script/script.h"
#include "grape/utils/file_system.h"
#include "test_helpers.h"

namespace {

namespace ekf = grape::ekf;

//-------------------------------------------------------------------------------------------------
/// @return Path to the shipped configuration, as the example finds it
auto shippedConfigPath(const std::filesystem::path& name = "ekf/ekf.lua") -> std::filesystem::path {
  const auto path = grape::utils::resolveFilePath(name);
  REQUIRE(path.has_value());
  return *path;  // NOLINT(bugprone-unchecked-optional-access)
}

//-------------------------------------------------------------------------------------------------
/// @return Configuration read from the shipped script with Lua statements appended: they run
/// after the script, so they can change or remove any value
auto shippedConfigWith(std::string_view statements) -> ekf::Config {
  auto file = std::ifstream{ shippedConfigPath() };
  auto script = std::string{ std::istreambuf_iterator<char>{ file }, {} };
  script.append("\n").append(statements);
  return ekf::Config::fromConfig(grape::script::ConfigScript::fromString(script).table());
}

//-------------------------------------------------------------------------------------------------
void checkSame(double actual, double expected) {
  // Lua evaluates the script's unit conversions in a different order than C++ does
  static constexpr auto REL_TOL = 1e-12;
  CHECK(actual == Catch::Approx(expected).epsilon(REL_TOL));
}

//-------------------------------------------------------------------------------------------------
void checkSame(const ekf::Vec3& actual, const ekf::Vec3& expected) {
  for (auto idx = 0UZ; idx < 3; ++idx) {
    checkSame(actual(idx), expected(idx));
  }
}

//-------------------------------------------------------------------------------------------------
void checkSame(const ekf::Config& actual, const ekf::Config& expected) {
  checkSame(actual.max_delay.count(), expected.max_delay.count());
  checkSame(actual.reset_timeout.count(), expected.reset_timeout.count());
  checkSame(actual.position_hold_std, expected.position_hold_std);
  CHECK(actual.height_reference == expected.height_reference);

  const auto& noise = actual.process_noise;
  const auto& noise_exp = expected.process_noise;
  checkSame(noise.gyro_noise, noise_exp.gyro_noise);
  checkSame(noise.accel_noise, noise_exp.accel_noise);
  checkSame(noise.gyro_bias_drift, noise_exp.gyro_bias_drift);
  checkSame(noise.accel_bias_drift, noise_exp.accel_bias_drift);
  checkSame(noise.mag_field_drift, noise_exp.mag_field_drift);
  checkSame(noise.mag_bias_drift, noise_exp.mag_bias_drift);

  checkSame(actual.imu.filter_period.count(), expected.imu.filter_period.count());
  checkSame(actual.imu.gyro_bias_limit, expected.imu.gyro_bias_limit);
  checkSame(actual.imu.accel_bias_limit, expected.imu.accel_bias_limit);

  const auto& align = actual.alignment;
  const auto& align_exp = expected.alignment;
  checkSame(align.duration.count(), align_exp.duration.count());
  checkSame(align.max_angular_rate, align_exp.max_angular_rate);
  checkSame(align.max_specific_force_error, align_exp.max_specific_force_error);
  checkSame(align.tilt_std, align_exp.tilt_std);
  checkSame(align.unknown_heading_std, align_exp.unknown_heading_std);
  checkSame(align.velocity_std, align_exp.velocity_std);
  checkSame(align.position_std, align_exp.position_std);
  checkSame(align.gyro_bias_std, align_exp.gyro_bias_std);
  checkSame(align.accel_bias_std, align_exp.accel_bias_std);
  checkSame(align.mag_field_std, align_exp.mag_field_std);
  checkSame(align.mag_bias_std, align_exp.mag_bias_std);

  const auto& gnss = actual.gnss;
  const auto& gnss_exp = expected.gnss;
  CHECK(gnss.enabled == gnss_exp.enabled);
  checkSame(gnss.delay.count(), gnss_exp.delay.count());
  checkSame(gnss.antenna.coordinates(), gnss_exp.antenna.coordinates());
  CHECK(gnss.min_fix == gnss_exp.min_fix);
  checkSame(gnss.max_horizontal_accuracy, gnss_exp.max_horizontal_accuracy);
  checkSame(gnss.max_vertical_accuracy, gnss_exp.max_vertical_accuracy);
  checkSame(gnss.max_speed_accuracy, gnss_exp.max_speed_accuracy);
  checkSame(gnss.min_position_std, gnss_exp.min_position_std);
  checkSame(gnss.min_velocity_std, gnss_exp.min_velocity_std);
  checkSame(gnss.position_gate, gnss_exp.position_gate);
  checkSame(gnss.velocity_gate, gnss_exp.velocity_gate);
  checkSame(gnss.height_gate, gnss_exp.height_gate);

  const auto& heading = actual.gnss_heading;
  const auto& heading_exp = expected.gnss_heading;
  CHECK(heading.enabled == heading_exp.enabled);
  checkSame(heading.delay.count(), heading_exp.delay.count());
  checkSame(heading.baseline.coordinates(), heading_exp.baseline.coordinates());
  checkSame(heading.min_std, heading_exp.min_std);
  checkSame(heading.gate, heading_exp.gate);

  CHECK(actual.baro.enabled == expected.baro.enabled);
  checkSame(actual.baro.delay.count(), expected.baro.delay.count());
  checkSame(actual.baro.noise, expected.baro.noise);
  checkSame(actual.baro.gate, expected.baro.gate);
  checkSame(actual.baro.offset_drift, expected.baro.offset_drift);

  const auto& mag = actual.mag;
  const auto& mag_exp = expected.mag;
  CHECK(mag.fusion == mag_exp.fusion);
  checkSame(mag.delay.count(), mag_exp.delay.count());
  checkSame(mag.noise, mag_exp.noise);
  checkSame(mag.gate, mag_exp.gate);
  REQUIRE(mag.declination.has_value() == mag_exp.declination.has_value());
  if (mag.declination) {
    checkSame(*mag.declination,
              *mag_exp.declination);  // NOLINT(bugprone-unchecked-optional-access)
  }
  checkSame(mag.declination_std, mag_exp.declination_std);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("The shipped configuration describes the simulated vehicle", "[ekf][config]") {
  // config/ekf.lua, the simulator and the C++ defaults must not drift apart: the example relies
  // on the first two agreeing, and the script documents the defaults
  const auto script = grape::script::ConfigScript::fromFile(shippedConfigPath());
  const auto config = ekf::Config::fromConfig(script.table());
  checkSame(config, ekf::test::matchingConfig(ekf::SimulationConfig{}));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("The Sense HAT configuration is valid without GNSS", "[ekf][config]") {
  const auto path = shippedConfigPath("ekf/sense_hat.lua");
  const auto config = ekf::Config::fromConfig(grape::script::ConfigScript::fromFile(path).table());
  CHECK_FALSE(config.gnss.enabled);
  CHECK_FALSE(config.gnss_heading.enabled);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Scripts read enumerations by name and optional values", "[ekf][config]") {
  const auto config = shippedConfigWith(R"(
    height_reference = "Gnss"
    gnss.min_fix = "RtkFixed"
    mag.fusion = "HeadingOnly"
    mag.declination = nil
  )");
  CHECK(config.height_reference == ekf::HeightReference::Gnss);
  CHECK(config.gnss.min_fix == ekf::GnssFix::RtkFixed);
  CHECK(config.mag.fusion == ekf::MagFusion::HeadingOnly);
  CHECK_FALSE(config.mag.declination.has_value());
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Incomplete or invalid scripts are refused", "[ekf][config]") {
  using Catch::Matchers::ContainsSubstring;
  // Errors in a nested table name the table: several tables share key names
  CHECK_THROWS_WITH(shippedConfigWith("baro.noise = nil"), ContainsSubstring("In baro"));
  CHECK_THROWS_WITH(shippedConfigWith("max_delay = nil"), ContainsSubstring("max_delay"));
  // Wrong types
  CHECK_THROWS_AS(shippedConfigWith(R"(gnss.enabled = "yes")"), grape::Exception);
  CHECK_THROWS_AS(shippedConfigWith(R"(mag.declination = "east")"), grape::Exception);
  // Unknown enumerator
  CHECK_THROWS_WITH(shippedConfigWith(R"(mag.fusion = "Partial")"),
                    ContainsSubstring("'Partial' is not a valid value"));
  // Displacements need exactly three coordinates
  CHECK_THROWS_WITH(shippedConfigWith("gnss.antenna = { 0.1, 0 }"),
                    ContainsSubstring("expected 3 coordinates"));
  // A complete script must still pass validate()
  CHECK_THROWS_WITH(shippedConfigWith("process_noise.gyro_noise = -1"),
                    ContainsSubstring("process_noise.gyro_noise must be positive"));
}

}  // namespace
