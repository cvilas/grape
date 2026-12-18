//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/ekf/imu_down_sampler.h"

namespace grape::ekf {

//-------------------------------------------------------------------------------------------------
ImuDownSampler::ImuDownSampler(Seconds period) : period_(period) {
}

//-------------------------------------------------------------------------------------------------
auto ImuDownSampler::push(const ImuSample& sample, const Vec3& gyro_bias)
    -> std::optional<ImuSample> {
  static constexpr auto HALF = 0.5;
  const auto& delta_angle = sample.delta_angle.coordinates();
  // Each increment is resolved in the body frame at the start of its own interval: rotate it
  // into the frame at the start of the period, by how far the body has truly turned
  delta_velocity_ = delta_velocity_ + (corrected_ * sample.delta_velocity.coordinates());
  rotation_ = rotation_ * expMatrix(delta_angle);
  corrected_ = corrected_ * expMatrix(delta_angle - (gyro_bias * sample.delta_time.count()));
  delta_time_ += sample.delta_time;
  time_ = sample.time;

  // Emit when the next raw sample would overshoot the period by more than it undershoots now
  if (delta_time_ < period_ - (sample.delta_time * HALF)) {
    return std::nullopt;
  }
  const auto out = pending();
  rotation_ = linalg::identity<3>();
  corrected_ = linalg::identity<3>();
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
    .delta_angle = linalg::Vector3<Body>{ logQuaternion(Quat::fromMatrix(rotation_)) },
    .delta_velocity = linalg::Vector3<Body>{ delta_velocity_ },
  };
}

}  // namespace grape::ekf
