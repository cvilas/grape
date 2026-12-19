//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/ekf/imu_down_sampler.h"

namespace grape::ekf {

//-------------------------------------------------------------------------------------------------
ImuDownSampler::ImuDownSampler(Seconds period) : period_(period) {
}

//-------------------------------------------------------------------------------------------------
auto ImuDownSampler::push(const ImuSample& sample, const Vec3& gyro_bias) -> std::optional<Sample> {
  static constexpr auto HALF = 0.5;
  const auto bias_angle = gyro_bias * sample.delta_time.count();
  const auto& delta_velocity = sample.delta_velocity.coordinates();
  const auto delta_angle = sample.delta_angle.coordinates() - bias_angle;
  const auto turn = expMatrix(delta_angle);

  // How the sums depend on the bias removed. A bias error δb turns the rotation so far, C, to
  // C Exp(A δb), so the rotated increment C Δv changes by -C [Δv]x A δb. This sample's rotation
  // then carries A into the frame at its end, and adds its own -J_r(Δθ') dt.
  auto& jacobians = gyro_bias_jacobians_;
  jacobians.velocity =
      jacobians.velocity - (corrected_ * skew(delta_velocity) * jacobians.attitude);
  jacobians.attitude = (linalg::transpose(turn) * jacobians.attitude) -
                       (rightJacobian(delta_angle) * sample.delta_time.count());

  // Each increment is resolved in the body frame at the start of its own interval: rotate it
  // into the frame at the start of the period, by how far the body has truly turned
  delta_velocity_ = delta_velocity_ + (corrected_ * delta_velocity);
  corrected_ = corrected_ * turn;
  bias_angle_ = bias_angle_ + bias_angle;
  delta_time_ += sample.delta_time;
  time_ = sample.time;

  // Emit when the next raw sample would overshoot the period by more than it undershoots now
  if (delta_time_ < period_ - (sample.delta_time * HALF)) {
    return std::nullopt;
  }
  auto out = std::optional<Sample>{};
  if (const auto period = pending()) {
    out = Sample{ *period, gyro_bias_jacobians_ };
  }
  corrected_ = linalg::identity<3>();
  bias_angle_ = Vec3{};
  gyro_bias_jacobians_ = {};
  delta_velocity_ = Vec3{};
  delta_time_ = Seconds{ 0. };
  time_.reset();
  return out;
}

//-------------------------------------------------------------------------------------------------
auto ImuDownSampler::pending() const -> std::optional<ImuSample> {
  if (!time_) {
    return std::nullopt;
  }
  return ImuSample{
    .time = *time_,
    .delta_time = delta_time_,
    .delta_angle =
        linalg::Vector3<Body>{ logQuaternion(Quat::fromMatrix(corrected_)) + bias_angle_ },
    .delta_velocity = linalg::Vector3<Body>{ delta_velocity_ },
  };
}

}  // namespace grape::ekf
