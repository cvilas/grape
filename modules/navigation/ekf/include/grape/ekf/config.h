//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <cstdint>
#include <expected>
#include <optional>

#include "grape/ekf/propagation.h"
#include "grape/ekf/types.h"
#include "grape/error.h"
#include "grape/script/script.h"

namespace grape::ekf {

//=================================================================================================
// Estimator configuration. SI units throughout. Defaults follow PX4 EKF2 where it has an
// equivalent parameter (named in the comments), converted to spectral densities at 100 Hz.
// See docs/tuning.md.
//
// Each structure has a fromConfig() factory that builds it whole from a configuration script
// table (grape::script), so that a configuration can be const. The script's keys are the member
// names, and every key is required except mag.declination; config/ekf.lua is a complete example.
// The factories throw (grape::panic) on a missing key, a value of the wrong type, and, in
// Config::fromConfig(), a configuration that fails validate().
//=================================================================================================

/// Which height source the altitude follows directly. Others are fused through an offset estimate
/// (HeightBiasEstimator).
enum class HeightReference : std::uint8_t { Baro, Gnss };

/// How the magnetometer is used
enum class MagFusion : std::uint8_t {
  Disabled,     //!< Not used
  Full,         //!< Three-axis fusion: corrects heading, tilt, field and offset
  HeadingOnly,  //!< Three-axis fusion that corrects only heading, body-z gyro bias, field and
                //!< offset: magnetic disturbances, which mostly distort inclination, cannot tilt
                //!< the attitude
};

// Defaults are documented tuning values, not magic numbers
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

//-------------------------------------------------------------------------------------------------
/// Initial alignment: the vehicle must be still while the filter levels itself
struct AlignmentConfig {
  [[nodiscard]] static auto fromConfig(const script::ConfigTable& table) -> AlignmentConfig;

  Seconds duration{ 1. };                 //!< Averaging time for the accelerometer
  double max_angular_rate{ 0.1 };         //!< Rotation above this (rad/s) restarts alignment
  double max_specific_force_error{ 1. };  //!< ||f| - g| above this (m/s²) restarts alignment
  double tilt_std{ 0.05 };                //!< Initial roll/pitch uncertainty (rad)
  double unknown_heading_std{ 1. };  //!< Initial heading uncertainty without a heading source (rad)
  double velocity_std{ 0.5 };        //!< Initial velocity uncertainty (m/s)
  double position_std{ 100. };       //!< Initial position uncertainty before GNSS (m)
  double gyro_bias_std{ 0.1 };       //!< EKF2_GBIAS_INIT (rad/s)
  double accel_bias_std{ 0.2 };      //!< EKF2_ABIAS_INIT (m/s²)
  double mag_field_std{ 1e-5 };      //!< Initial Earth field uncertainty (T)
  double mag_bias_std{ 1e-5 };       //!< Initial hard-iron offset uncertainty (T)
};

//-------------------------------------------------------------------------------------------------
struct ImuConfig {
  [[nodiscard]] static auto fromConfig(const script::ConfigTable& table) -> ImuConfig;

  Seconds filter_period{ 0.01 };   //!< EKF2_PREDICT_US: prediction (and fusion) period
  double gyro_bias_limit{ 0.2 };   //!< Gyro bias estimate is clamped to ± this (rad/s)
  double accel_bias_limit{ 0.4 };  //!< EKF2_ABL_LIM: accelerometer bias clamp (m/s²)
};

//-------------------------------------------------------------------------------------------------
struct GnssConfig {
  [[nodiscard]] static auto fromConfig(const script::ConfigTable& table) -> GnssConfig;

  bool enabled{ true };
  Seconds delay{ 0.11 };  //!< SENS_GNSS0_DELAY: subtracted from sample times
  linalg::Displacement<Body, Body, PrimaryAntenna> antenna;  //!< SENS_GNSS0_OFF*: lever arm (m)
  GnssFix min_fix{ GnssFix::Fix3D };                         //!< Weaker fixes are not used
  double max_horizontal_accuracy{ 5. };                      //!< GNSS_REQ_EPH (m); PX4 default 3
  double max_vertical_accuracy{ 10. };                       //!< GNSS_REQ_EPV (m); PX4 default 5
  double max_speed_accuracy{ 1. };  //!< GNSS_REQ_SACC (m/s); PX4 default 0.5
  double min_position_std{ 0.5 };   //!< EKF2_GPS_P_NOISE: floor on reported accuracy (m)
  double min_velocity_std{ 0.3 };   //!< EKF2_GPS_V_NOISE: floor on reported accuracy (m/s)
  double position_gate{ 5. };       //!< EKF2_GPS_P_GATE (standard deviations)
  double velocity_gate{ 5. };       //!< EKF2_GPS_V_GATE (standard deviations)
  double height_gate{ 5. };         //!< Gate for GNSS height (standard deviations)
};

//-------------------------------------------------------------------------------------------------
struct GnssHeadingConfig {
  [[nodiscard]] static auto fromConfig(const script::ConfigTable& table) -> GnssHeadingConfig;

  bool enabled{ false };
  Seconds delay{ 0.11 };  //!< Subtracted from sample times
  /// Baseline from primary to secondary antenna, in the body frame (m). Must not be vertical.
  linalg::Displacement<Body, PrimaryAntenna, SecondaryAntenna> baseline;
  double min_std{ 0.02 };  //!< Floor on reported accuracy (rad)
  double gate{ 3. };       //!< EKF2_HDG_GATE (standard deviations); PX4 default 2.6
};

//-------------------------------------------------------------------------------------------------
struct BaroConfig {
  [[nodiscard]] static auto fromConfig(const script::ConfigTable& table) -> BaroConfig;

  bool enabled{ true };
  Seconds delay{ 0. };          //!< EKF2_BARO_DELAY
  double noise{ 1. };           //!< EKF2_BARO_NOISE (m). PX4's 3.5 m allows for propeller wash.
  double gate{ 5. };            //!< EKF2_BARO_GATE (standard deviations)
  double offset_drift{ 0.05 };  //!< Random walk of the pressure-altitude offset (m/√s)
};

//-------------------------------------------------------------------------------------------------
struct MagConfig {
  [[nodiscard]] static auto fromConfig(const script::ConfigTable& table) -> MagConfig;

  MagFusion fusion{ MagFusion::Full };
  Seconds delay{ 0. };   //!< EKF2_MAG_DELAY
  double noise{ 5e-6 };  //!< EKF2_MAG_NOISE (T per axis)
  double gate{ 3. };     //!< EKF2_MAG_GATE (standard deviations)
  /// Local declination (rad, east of true north). Without it, and without GNSS heading, true
  /// heading is not observable: the filter then reports magnetic heading. Optional in a script:
  /// leave it out (or nil) when unknown.
  std::optional<double> declination;
  double declination_std{ 0.02 };  //!< Uncertainty of the declination (rad)
};

//-------------------------------------------------------------------------------------------------
struct Config {
  /// @return Configuration read from a script table. Throws if it is incomplete or invalid.
  [[nodiscard]] static auto fromConfig(const script::ConfigTable& table) -> Config;

  /// EKF2_DELAY_MAX: how far the fusion horizon lags the newest IMU sample. Must exceed every
  /// sensor delay plus its transport latency.
  Seconds max_delay{ 0.2 };
  /// An aiding source whose measurements are all rejected for this long is trusted again: the
  /// states it observes are reset to it (EKF2_*_RESET timeouts)
  Seconds reset_timeout{ 5. };
  /// Position uncertainty held before GNSS is available (m)
  double position_hold_std{ 1. };
  HeightReference height_reference{ HeightReference::Baro };

  /// EKF2_GYR_NOISE, EKF2_ACC_NOISE, EKF2_GYR_B_NOISE, EKF2_ACC_B_NOISE, EKF2_MAG_E_NOISE,
  /// EKF2_MAG_B_NOISE, as densities
  ProcessNoise process_noise{
    .gyro_noise = 1.5e-3,
    .accel_noise = 3.5e-2,
    .gyro_bias_drift = 1e-4,
    .accel_bias_drift = 3e-4,
    .mag_field_drift = 1e-8,
    .mag_bias_drift = 1e-9,
  };
  ImuConfig imu;
  AlignmentConfig alignment;
  GnssConfig gnss;
  GnssHeadingConfig gnss_heading;
  BaroConfig baro;
  MagConfig mag;
};

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

/// @return The configuration if it is consistent, otherwise a description of the first problem
[[nodiscard]] auto validate(const Config& config) -> std::expected<Config, Error>;

}  // namespace grape::ekf
