//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/ekf/propagation.h"

#include "grape/ekf/geodesy.h"

namespace grape::ekf {

namespace {

//-------------------------------------------------------------------------------------------------
/// Earth-related rates and gravity at the nominal state, resolved in NED
struct EarthTerms {
  Vec3 earth_rate;      //!< ω_ie
  Vec3 transport_rate;  //!< ω_en
  Vec3 coriolis_rate;   //!< 2 ω_ie + ω_en: rotation rate in the Coriolis and transport terms
  Vec3 gravity;         //!< g_n = [0, 0, γ]
};

//-------------------------------------------------------------------------------------------------
auto earthTerms(const NominalState& state) -> EarthTerms {
  const auto earth_rate = earthRate(state.position.latitude);
  const auto transport_rate = transportRate(state.position, state.velocity);
  return {
    .earth_rate = earth_rate,
    .transport_rate = transport_rate,
    .coriolis_rate = earth_rate + earth_rate + transport_rate,
    .gravity = Vec3{ 0., 0., normalGravity(state.position.latitude, state.position.altitude) },
  };
}

//-------------------------------------------------------------------------------------------------
/// Rotation of the body over the interval, relative to inertial space, to mid-interval
auto halfBodyRotation(const NominalState& state, const ImuSample& imu) -> Mat3 {
  static constexpr auto HALF = 0.5;
  const auto dt = imu.delta_time.count();
  return expMatrix((imu.delta_angle.coordinates() - (state.gyro_bias * dt)) * HALF);
}

//-------------------------------------------------------------------------------------------------
/// Resolves a vector in the NED frame at mid-interval from the body frame at the start of the
/// interval: NED turns by ω_in dt meanwhile, so to second order Exp(-ω_in dt / 2) C_nb.
auto bodyToMidNed(const NominalState& state, const ImuSample& imu, const EarthTerms& earth)
    -> Mat3 {
  static constexpr auto HALF = 0.5;
  const auto dt = imu.delta_time.count();
  return expMatrix((earth.earth_rate + earth.transport_rate) * (-HALF * dt)) * rotation(state);
}

//-------------------------------------------------------------------------------------------------
/// Bias-corrected velocity increment, resolved in NED. Δv is resolved in the body frame at the
/// start of the interval. The bias is fixed in the body, which turns over the interval: to second
/// order, it acts through the mid-interval body frame.
auto specificForceIncrementNed(const NominalState& state, const ImuSample& imu,
                               const EarthTerms& earth) -> Vec3 {
  const auto dt = imu.delta_time.count();
  const auto bias = halfBodyRotation(state, imu) * state.accel_bias * dt;
  return bodyToMidNed(state, imu, earth) * (imu.delta_velocity.coordinates() - bias);
}

//-------------------------------------------------------------------------------------------------
/// Writes a 3x3 block into a 21x21 matrix at the given state blocks
template <StateBlock Row, StateBlock Col>
void setBlock(Covariance& mat, const Mat3& sub) {
  linalg::setSubmatrix<Row.index, Col.index>(mat, sub);
}

}  // namespace

//-------------------------------------------------------------------------------------------------
auto predictState(const NominalState& state, const ImuSample& imu) -> NominalState {
  const auto dt = imu.delta_time.count();
  const auto earth = earthTerms(state);
  const auto c_nb = rotation(state);

  // Attitude: the body rotates relative to inertial space by the corrected delta angle, while the
  // NED frame itself rotates by (ω_ie + ω_en) dt. Removing the latter from the body increment
  // keeps C_nb relative to the moving NED frame: C(k+1) = Exp(-ω_in dt) C(k) Exp(Δθ).
  const auto nav_rate = earth.earth_rate + earth.transport_rate;
  const auto delta_angle = imu.delta_angle.coordinates() - (state.gyro_bias * dt) -
                           (linalg::transpose(c_nb) * nav_rate * dt);
  const auto attitude = linalg::normalized(state.attitude * expQuaternion(delta_angle));

  // Velocity: specific force increment rotated to NED, plus gravity, minus the Coriolis and
  // transport-rate terms
  const auto coriolis = linalg::cross(earth.coriolis_rate, state.velocity);
  const auto velocity = state.velocity + specificForceIncrementNed(state, imu, earth) +
                        ((earth.gravity - coriolis) * dt);

  // Position: trapezoidal integration of velocity, applied through the geodetic retraction
  const auto position = displace(state.position, (state.velocity + velocity) * (0.5 * dt));

  auto next = state;
  next.attitude = attitude;
  next.velocity = velocity;
  next.position = position;
  return next;
}

//-------------------------------------------------------------------------------------------------
auto transitionMatrix(const NominalState& state, const ImuSample& imu,
                      const std::optional<GyroBiasJacobians>& gyro_bias_jacobians) -> Covariance {
  using namespace state;
  const auto dt = imu.delta_time.count();
  const auto earth = earthTerms(state);
  const auto c_nb = rotation(state);
  const auto eye = linalg::identity<3>();
  const auto delta_velocity_ned = specificForceIncrementNed(state, imu, earth);

  const auto nav_rate = earth.earth_rate + earth.transport_rate;
  const auto delta_angle = imu.delta_angle.coordinates() - (state.gyro_bias * dt) -
                           (linalg::transpose(c_nb) * nav_rate * dt);
  // A bias error turns the body's rotation over the interval, Exp(Δθ'), to Exp(Δθ') Exp(A δb_g).
  // For a raw sample A = -J_r(Δθ') dt; a down-sampled one composed many, and carries its own.
  const auto bias_jacobians = gyro_bias_jacobians.value_or(GyroBiasJacobians{
      .attitude = rightJacobian(delta_angle) * -dt,
      .velocity = Mat3{},
  });

  auto f_mat = linalg::identity<SIZE>();
  // δθ' = (I - [ω_in]x dt) δθ + C_nb Exp(Δθ') A δb_g
  setBlock<ATTITUDE, ATTITUDE>(f_mat, eye - (skew(nav_rate) * dt));
  setBlock<ATTITUDE, GYRO_BIAS>(f_mat, c_nb * expMatrix(delta_angle) * bias_jacobians.attitude);
  // δv' = δv - [C_nb Δv]x δθ - [2ω_ie + ω_en]x δv dt - C_nb δb_a dt
  const auto f_v_theta = -skew(delta_velocity_ned);
  const auto f_v_v = eye - (skew(earth.coriolis_rate) * dt);
  // The bias acts through the mid-interval body frame, which a gyro bias error also turns. A
  // down-sampled increment depends on the gyro bias too, through the rotations that combined it.
  const auto body_to_ned = bodyToMidNed(state, imu, earth);
  const auto to_mid_ned = body_to_ned * halfBodyRotation(state, imu);
  const auto f_v_ba = to_mid_ned * -dt;
  const auto f_v_bg = (to_mid_ned * skew(state.accel_bias) * (-0.5 * dt * dt)) +
                      (body_to_ned * bias_jacobians.velocity);
  setBlock<VELOCITY, ATTITUDE>(f_mat, f_v_theta);
  setBlock<VELOCITY, VELOCITY>(f_mat, f_v_v);
  setBlock<VELOCITY, GYRO_BIAS>(f_mat, f_v_bg);
  setBlock<VELOCITY, ACCEL_BIAS>(f_mat, f_v_ba);
  // δp' = δp + (δv + δv') dt / 2, from the trapezoidal position update
  const auto half_dt = 0.5 * dt;
  setBlock<POSITION, ATTITUDE>(f_mat, f_v_theta * half_dt);
  setBlock<POSITION, VELOCITY>(f_mat, (eye + f_v_v) * half_dt);
  setBlock<POSITION, GYRO_BIAS>(f_mat, f_v_bg * half_dt);
  setBlock<POSITION, ACCEL_BIAS>(f_mat, f_v_ba * half_dt);
  // Biases and magnetic field: random walks, identity blocks
  return f_mat;
}

//-------------------------------------------------------------------------------------------------
auto processNoise(const ProcessNoise& noise, Seconds dt) -> Covariance {
  using namespace state;
  const auto seconds = dt.count();
  auto q_mat = Covariance{};
  const auto set_diagonal = [&q_mat, seconds](StateBlock block, double density) {
    for (auto i = block.index; i < block.index + block.size; ++i) {
      q_mat(i, i) = density * density * seconds;
    }
  };
  // IMU noise enters attitude and velocity through C_nb. Gyro and accelerometer noise are
  // isotropic, so C_nb (σ² dt I) C_nbᵀ = σ² dt I: no rotation needed.
  set_diagonal(ATTITUDE, noise.gyro_noise);
  set_diagonal(VELOCITY, noise.accel_noise);
  set_diagonal(GYRO_BIAS, noise.gyro_bias_drift);
  set_diagonal(ACCEL_BIAS, noise.accel_bias_drift);
  set_diagonal(MAG_FIELD, noise.mag_field_drift);
  set_diagonal(MAG_BIAS, noise.mag_bias_drift);
  return q_mat;
}

//-------------------------------------------------------------------------------------------------
auto predictCovariance(const Covariance& covariance, const NominalState& state,
                       const ImuSample& imu, const ProcessNoise& noise,
                       const std::optional<GyroBiasJacobians>& gyro_bias_jacobians) -> Covariance {
  const auto f_mat = transitionMatrix(state, imu, gyro_bias_jacobians);
  auto predicted =
      (f_mat * covariance * linalg::transpose(f_mat)) + processNoise(noise, imu.delta_time);
  // Round-off makes the product slightly asymmetric; restore exact symmetry
  for (auto row = 0UZ; row < state::SIZE; ++row) {
    for (auto col = row + 1UZ; col < state::SIZE; ++col) {
      const auto mean = 0.5 * (predicted(row, col) + predicted(col, row));
      predicted(row, col) = mean;
      predicted(col, row) = mean;
    }
  }
  return predicted;
}

}  // namespace grape::ekf
