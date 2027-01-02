//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <cmath>
#include <numbers>

#include "grape/linalg/matrix.h"
#include "grape/linalg/quaternion.h"

namespace grape::nav_interface {

using Vec3 = linalg::Vector<3>;
using Mat3 = linalg::Matrix<3, 3>;
using Quat = linalg::Quaterniond;

//=================================================================================================
// Rotation helpers. See modules/navigation/ekf/docs/ekf_primer.md, section 3.
//
// Attitude is stored as the linalg quaternion q_nb whose rotationMatrix() is C_nb, the direction
// cosine matrix that re-expresses body vectors in NED: v_n = C_nb * v_b. linalg quaternions follow
// the JPL convention (Trawny & Roumeliotis), where C(p * q) = C(p) * C(q). The helpers below hide
// that convention: callers work with rotation matrices and rotation vectors only.
//=================================================================================================

//-------------------------------------------------------------------------------------------------
/// @return Skew-symmetric matrix [v]x such that [v]x * w = v x w
constexpr auto skew(const Vec3& vec) -> Mat3 {
  return Mat3{
    0.,      -vec(2), vec(1),   //
    vec(2),  0.,      -vec(0),  //
    -vec(1), vec(0),  0.,
  };
}

//-------------------------------------------------------------------------------------------------
/// @return Exp(θ) = I + sin|θ|/|θ| [θ]x + (1 - cos|θ|)/|θ|² [θ]x² (Rodrigues' formula): the
/// rotation matrix of a rotation by |θ| about θ/|θ|. A vector v is rotated to Exp(θ) v.
inline auto expMatrix(const Vec3& theta) -> Mat3 {
  static constexpr auto SMALL_ANGLE = 1e-6;
  const auto angle = linalg::norm(theta);
  const auto small = angle < SMALL_ANGLE;  // use the Taylor series
  const auto sin_term = small ? 1. : std::sin(angle) / angle;
  const auto cos_term = small ? 0.5 : (1. - std::cos(angle)) / (angle * angle);
  const auto sk = skew(theta);
  return linalg::identity<3>() + (sk * sin_term) + ((sk * sk) * cos_term);
}

//-------------------------------------------------------------------------------------------------
/// @return Right Jacobian J_r(θ) = I - (1 - cos|θ|)/|θ|² [θ]x + (|θ| - sin|θ|)/|θ|³ [θ]x²: to first
/// order, Exp(θ + δθ) = Exp(θ) Exp(J_r(θ) δθ)
inline auto rightJacobian(const Vec3& theta) -> Mat3 {
  static constexpr auto SMALL_ANGLE = 1e-6;
  const auto angle = linalg::norm(theta);
  const auto angle2 = angle * angle;
  const auto small = angle < SMALL_ANGLE;  // use the Taylor series
  const auto cos_term = small ? 0.5 : (1. - std::cos(angle)) / angle2;
  const auto sin_term = small ? 1. / 6. : (angle - std::sin(angle)) / (angle2 * angle);
  const auto sk = skew(theta);
  return linalg::identity<3>() - (sk * cos_term) + ((sk * sk) * sin_term);
}

//-------------------------------------------------------------------------------------------------
/// @return Unit quaternion q with rotationMatrix(q) == expMatrix(theta). Accurate for any angle,
/// including zero.
inline auto expQuaternion(const Vec3& theta) -> Quat {
  static constexpr auto SMALL_ANGLE = 1e-6;
  const auto angle = linalg::norm(theta);
  const auto half = 0.5 * angle;
  // sin(half)/angle, with its Taylor series near zero
  const auto scale =
      (angle < SMALL_ANGLE) ? 0.5 * (1. - (half * half / 6.)) : std::sin(half) / angle;
  // JPL convention: a passive rotation, so the vector part has the opposite sign of the Hamilton
  // quaternion for the same rotation matrix
  return {
    .x = -theta(0) * scale,
    .y = -theta(1) * scale,
    .z = -theta(2) * scale,
    .w = std::cos(half),
  };
}

//-------------------------------------------------------------------------------------------------
/// @return Rotation vector θ (|θ| <= π) with expQuaternion(θ) == ±q. Inverse of expQuaternion().
/// Precondition: q has unit norm.
inline auto logQuaternion(const Quat& quat) -> Vec3 {
  // q and -q are the same rotation: pick w >= 0 for the shortest rotation vector
  const auto sign = (quat.w < 0.) ? -1. : 1.;
  const auto vec = Vec3{ -sign * quat.x, -sign * quat.y, -sign * quat.z };
  const auto vec_norm = linalg::norm(vec);
  static constexpr auto SMALL = 1e-12;
  const auto scale = (vec_norm < SMALL) ? 2. : 2. * std::atan2(vec_norm, sign * quat.w) / vec_norm;
  return vec * scale;
}

//-------------------------------------------------------------------------------------------------
/// @return angle wrapped to [-π, π)
inline auto wrapPi(double angle) -> double {
  return std::remainder(angle, 2 * std::numbers::pi);
}

//=================================================================================================
/// Roll, pitch and yaw (heading) for the 3-2-1 (yaw-pitch-roll) sequence, in radians
struct EulerAngles {
  double roll{ 0. };
  double pitch{ 0. };
  double yaw{ 0. };
};

//-------------------------------------------------------------------------------------------------
/// @return 3-2-1 Euler angles of C_nb. Pitch is in [-π/2, π/2]; roll and yaw are undefined (but
/// finite) at pitch = ±π/2.
inline auto eulerAngles(const Mat3& c_nb) -> EulerAngles {
  return {
    .roll = std::atan2(c_nb(2, 1), c_nb(2, 2)),
    .pitch = std::asin(std::fmax(-1., std::fmin(1., -c_nb(2, 0)))),
    .yaw = std::atan2(c_nb(1, 0), c_nb(0, 0)),
  };
}

//-------------------------------------------------------------------------------------------------
/// @return C_nb for 3-2-1 Euler angles: Exp(yaw z) Exp(pitch y) Exp(roll x)
inline auto fromEulerAngles(const EulerAngles& angles) -> Mat3 {
  return expMatrix(Vec3{ 0., 0., angles.yaw }) * expMatrix(Vec3{ 0., angles.pitch, 0. }) *
         expMatrix(Vec3{ angles.roll, 0., 0. });
}

}  // namespace grape::nav_interface
