//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <optional>

#include "grape/ekf/state.h"
#include "grape/ekf/types.h"

namespace grape::ekf {

//=================================================================================================
// Prediction step: the IMU drives the filter. See docs/ekf_primer.md, sections 4 and 5.
//
// An ImuSample used here covers one filter period (see ImuDownSampler). Its delta_velocity is
// resolved in the body frame at the start of the interval.
//=================================================================================================

/// Continuous-time noise model of the IMU and of the slowly varying states. All are spectral
/// densities: a variance grows by density² × dt over an interval dt.
struct ProcessNoise {
  double gyro_noise{ 0. };        //!< Angle random walk (rad/s/√Hz)
  double accel_noise{ 0. };       //!< Velocity random walk (m/s²/√Hz)
  double gyro_bias_drift{ 0. };   //!< Gyro bias random walk (rad/s/√s)
  double accel_bias_drift{ 0. };  //!< Accelerometer bias random walk (m/s²/√s)
  double mag_field_drift{ 0. };   //!< Earth field random walk (T/√s)
  double mag_bias_drift{ 0. };    //!< Hard-iron offset random walk (T/√s)
};

/// How a down-sampled IMU sample depends on the gyro bias estimate it was made with
/// (ImuDownSampler). To first order in a bias error δb, its bias-corrected rotation C becomes
/// C Exp(attitude δb), and its velocity increment changes by velocity δb, resolved in the body
/// frame at the start of the period.
struct GyroBiasJacobians {
  Mat3 attitude;
  Mat3 velocity;
};

/// @return Nominal state propagated over one IMU interval with the strapdown equations on a
/// rotating WGS-84 Earth (Earth rate, transport rate, Coriolis, normal gravity)
[[nodiscard]] auto predictState(const NominalState& state, const ImuSample& imu) -> NominalState;

/// @return Error-state transition matrix F for one IMU interval: δx(k+1) ≈ F δx(k), evaluated at
/// the nominal state at the start of the interval
/// @param gyro_bias_jacobians For a down-sampled sample, how it depends on the gyro bias; for a raw
/// sample, std::nullopt
[[nodiscard]] auto
transitionMatrix(const NominalState& state, const ImuSample& imu,
                 const std::optional<GyroBiasJacobians>& gyro_bias_jacobians = {}) -> Covariance;

/// @return Discrete process noise covariance Q for one IMU interval
[[nodiscard]] auto processNoise(const ProcessNoise& noise, Seconds dt) -> Covariance;

/// @return Predicted covariance F P Fᵀ + Q, symmetric
/// @param gyro_bias_jacobians As for transitionMatrix()
[[nodiscard]] auto
predictCovariance(const Covariance& covariance, const NominalState& state, const ImuSample& imu,
                  const ProcessNoise& noise,
                  const std::optional<GyroBiasJacobians>& gyro_bias_jacobians = {}) -> Covariance;

}  // namespace grape::ekf
