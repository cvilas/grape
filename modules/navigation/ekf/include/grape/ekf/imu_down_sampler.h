//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <optional>

#include "grape/ekf/propagation.h"
#include "grape/ekf/so3.h"
#include "grape/ekf/types.h"

namespace grape::ekf {

//=================================================================================================
/// Accumulates high-rate IMU samples into one sample per filter period.
///
/// The filter runs slower than the IMU (typically 100 Hz against 200 Hz to several kHz): covariance
/// prediction is the expensive step and gains nothing from a higher rate. Accumulation must not
/// lose motion, so increments are composed as rotations, not summed:
///
/// - Delta angles, corrected for the gyro bias, compose on SO(3): C ← C Exp(Δθ_i - b dt_i). The
///   output is Log(C) + Σ b dt_i, so that removing the bias from it, as predictState() does, gives
///   back C exactly. Removing it after composing measured rotations would not: rotations about
///   changing axes do not commute.
/// - Delta velocities, each resolved in the body frame at the start of its own interval, are
///   rotated by C into the body frame at the start of the period before being summed. Rotated by
///   the measured rotation instead, a bias would tilt gravity into a false horizontal acceleration.
///
/// This is exact for the coning and sculling between raw samples. Within a raw sample it belongs
/// upstream, in the IMU driver, where the raw rate is available: for example Savage's two-sample
/// correction (Savage 1998; PX4 IntegratorConing). See docs/ekf_primer.md, section 5.1.
class ImuDownSampler {
public:
  /// A filter-rate sample, and how it depends on the gyro bias the down-sampler removed from each
  /// raw increment. The covariance prediction needs it; the state prediction does not.
  struct Sample : ImuSample {
    GyroBiasJacobians gyro_bias_jacobians;
  };

  /// @param period Target filter period (> 0)
  explicit ImuDownSampler(Seconds period);

  /// Adds a raw sample
  /// @param gyro_bias The current gyro bias estimate (rad/s)
  /// @return The accumulated sample when a filter period is complete. Its delta_angle includes the
  /// bias, as a measurement would; its delta_velocity is resolved in the body frame at the start of
  /// the period.
  [[nodiscard]] auto push(const ImuSample& sample, const Vec3& gyro_bias) -> std::optional<Sample>;

  /// @return The samples accumulated since the last period completed, as push() would emit them if
  /// the period ended now; std::nullopt if there are none
  [[nodiscard]] auto pending() const -> std::optional<ImuSample>;

private:
  Seconds period_;
  Mat3 corrected_{ linalg::identity<3>() };  //!< Body at start of period <- body now
  Vec3 bias_angle_;                          //!< Gyro bias removed from corrected_ (rad)
  GyroBiasJacobians gyro_bias_jacobians_;    //!< Of corrected_ and delta_velocity_
  Vec3 delta_velocity_;                      //!< Resolved in body at start of period
  Seconds delta_time_{ 0. };
  std::optional<Timestamp> time_;  //!< Of the last sample accumulated, if any
};

}  // namespace grape::ekf
