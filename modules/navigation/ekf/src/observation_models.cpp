//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/ekf/observation_models.h"

#include <cmath>

#include "grape/ekf/geodesy.h"

namespace grape::ekf {

namespace {

//-------------------------------------------------------------------------------------------------
/// @return A row of a 3x3 matrix
auto rowOf(const Mat3& mat, std::size_t row) -> Vec3 {
  return Vec3{ mat(row, 0), mat(row, 1), mat(row, 2) };
}

//-------------------------------------------------------------------------------------------------
/// Gradient of atan2(vec(1), vec(0)) with respect to vec, or nullopt where it is undefined
auto azimuthGradient(const Vec3& vec) -> std::optional<Vec3> {
  static constexpr auto MIN_HORIZONTAL_SQUARED = 1e-12;
  const auto horizontal_sq = (vec(0) * vec(0)) + (vec(1) * vec(1));
  if (!(horizontal_sq > MIN_HORIZONTAL_SQUARED * linalg::dot(vec, vec))) {
    return std::nullopt;
  }
  return Vec3{ -vec(1) / horizontal_sq, vec(0) / horizontal_sq, 0. };
}

}  // namespace

//-------------------------------------------------------------------------------------------------
auto horizontalPosition(const NominalState& state, const Geodetic& measured, const Vec3& point_b,
                        double variance) -> std::array<ScalarObservation, 2> {
  using namespace state;
  // Predicted position, and its sensitivity to attitude: C_true r = C r - [C r]x δθ
  const auto lever_n = rotation(state) * point_b;
  const auto predicted = displace(state.position, lever_n);
  const auto innovation = displacementNed(predicted, measured);
  const auto d_theta = -skew(lever_n);

  auto obs = std::array<ScalarObservation, 2>{};
  for (auto axis = 0UZ; axis < obs.size(); ++axis) {
    auto& ob = obs.at(axis);
    ob.jacobian(POSITION.index + axis) = 1.;
    setBlock<ATTITUDE>(ob.jacobian, rowOf(d_theta, axis));
    ob.innovation = innovation(axis);
    ob.variance = variance;
  }
  return obs;
}

//-------------------------------------------------------------------------------------------------
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
auto gnssVelocity(const NominalState& state, const Vec3& measured_ned, const Vec3& antenna_b,
                  const Vec3& angular_rate_b, double variance) -> std::array<ScalarObservation, 3> {
  using namespace state;
  const auto c_nb = rotation(state);
  const auto lever_velocity_n = c_nb * linalg::cross(angular_rate_b, antenna_b);
  const auto innovation = measured_ned - (state.velocity + lever_velocity_n);
  const auto d_theta = -skew(lever_velocity_n);
  // ω = ω_measured - b_g, and ω x r = -[r]x ω, so ∂(C (ω x r))/∂b_g = C [r]x
  const auto d_gyro_bias = c_nb * skew(antenna_b);

  auto obs = std::array<ScalarObservation, 3>{};
  for (auto axis = 0UZ; axis < obs.size(); ++axis) {
    auto& ob = obs.at(axis);
    ob.jacobian(VELOCITY.index + axis) = 1.;
    setBlock<ATTITUDE>(ob.jacobian, rowOf(d_theta, axis));
    setBlock<GYRO_BIAS>(ob.jacobian, rowOf(d_gyro_bias, axis));
    ob.innovation = innovation(axis);
    ob.variance = variance;
  }
  return obs;
}

//-------------------------------------------------------------------------------------------------
auto altitude(const NominalState& state, double measured, const Vec3& point_b, double variance)
    -> ScalarObservation {
  using namespace state;
  const auto lever_n = rotation(state) * point_b;
  auto obs = ScalarObservation{};
  // altitude = h - (C r)_down. A down error δp_d lowers it; attitude moves the point by -[C r]x δθ.
  obs.jacobian(DOWN) = -1.;
  setBlock<ATTITUDE>(obs.jacobian, rowOf(skew(lever_n), 2));
  obs.innovation = measured - (state.position.altitude - lever_n(2));
  obs.variance = variance;
  return obs;
}

//-------------------------------------------------------------------------------------------------
auto gnssHeading(const NominalState& state, double measured, const Vec3& baseline_b,
                 double variance) -> std::optional<ScalarObservation> {
  using namespace state;
  const auto baseline_n = rotation(state) * baseline_b;
  const auto gradient = azimuthGradient(baseline_n);
  if (!gradient) {
    return std::nullopt;
  }
  auto obs = ScalarObservation{};
  // ∂ψ/∂δθ = (∂ψ/∂b_n) (∂b_n/∂δθ) = gᵀ (-[b_n]x) = (b_n x g)ᵀ
  setBlock<ATTITUDE>(obs.jacobian, linalg::cross(baseline_n, *gradient));
  obs.innovation = wrapPi(measured - std::atan2(baseline_n(1), baseline_n(0)));
  obs.variance = variance;
  return obs;
}

//-------------------------------------------------------------------------------------------------
auto magneticField(const NominalState& state, const Vec3& measured_b, double variance)
    -> std::array<ScalarObservation, 3> {
  using namespace state;
  const auto c_bn = linalg::transpose(rotation(state));
  const auto innovation = measured_b - ((c_bn * state.mag_field) + state.mag_bias);
  // C_trueᵀ m = Cᵀ (I - [δθ]x) m = Cᵀ m + Cᵀ [m]x δθ
  const auto d_theta = c_bn * skew(state.mag_field);

  auto obs = std::array<ScalarObservation, 3>{};
  for (auto axis = 0UZ; axis < obs.size(); ++axis) {
    auto& ob = obs.at(axis);
    setBlock<ATTITUDE>(ob.jacobian, rowOf(d_theta, axis));
    setBlock<MAG_FIELD>(ob.jacobian, rowOf(c_bn, axis));
    ob.jacobian(MAG_BIAS.index + axis) = 1.;
    ob.innovation = innovation(axis);
    ob.variance = variance;
  }
  return obs;
}

//-------------------------------------------------------------------------------------------------
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
auto magneticHeading(const NominalState& state, const Vec3& measured_b, double declination,
                     double noise) -> std::optional<ScalarObservation> {
  using namespace state;
  const auto field_n = rotation(state) * (measured_b - state.mag_bias);
  const auto gradient = azimuthGradient(field_n);
  if (!gradient) {
    return std::nullopt;
  }
  auto obs = ScalarObservation{};
  // Turning the vehicle by δψ turns the field it measures by δψ
  obs.jacobian(HEADING) = 1.;
  obs.innovation = wrapPi(declination - std::atan2(field_n(1), field_n(0)));
  obs.variance = noise * noise * linalg::dot(*gradient, *gradient);  // |g| = 1 / |horizontal field|
  return obs;
}

//-------------------------------------------------------------------------------------------------
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
auto magneticDeclination(const NominalState& state, double declination, double variance)
    -> std::optional<ScalarObservation> {
  using namespace state;
  const auto gradient = azimuthGradient(state.mag_field);
  if (!gradient) {
    return std::nullopt;
  }
  auto obs = ScalarObservation{};
  setBlock<MAG_FIELD>(obs.jacobian, *gradient);
  obs.innovation = wrapPi(declination - std::atan2(state.mag_field(1), state.mag_field(0)));
  obs.variance = variance;
  return obs;
}

}  // namespace grape::ekf
