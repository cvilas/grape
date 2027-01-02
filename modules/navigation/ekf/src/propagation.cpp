//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/ekf/propagation.h"

#include "grape/ekf/geodesy.h"

namespace grape::ekf {

namespace {

//-------------------------------------------------------------------------------------------------
/// What the predictions of state and covariance share over one IMU interval
struct Interval {
  double dt{ 0. };       //!< (s)
  Mat3 c_nb;             //!< Body to NED, at the start
  Vec3 nav_rate;         //!< ω_in = ω_ie + ω_en: rotation rate of NED, resolved in NED
  Vec3 coriolis_rate;    //!< 2 ω_ie + ω_en
  Vec3 delta_angle;      //!< Rotation of the body relative to NED, bias corrected
  Mat3 body_to_mid_ned;  //!< Body at the start to NED at mid-interval: Exp(-ω_in dt / 2) C_nb
  Mat3 mid_body_to_ned;  //!< Body at mid-interval to NED at mid-interval
  Vec3 delta_velocity;   //!< Specific force increment, bias corrected, resolved in NED
};

//-------------------------------------------------------------------------------------------------
auto intervalOf(const NominalState& state, const ImuSample& imu) -> Interval {
  const auto dt = imu.delta_time.count();
  const auto c_nb = rotation(state);
  const auto earth_rate = earthRate(state.position.latitude);
  const auto nav_rate = earth_rate + transportRate(state.position, state.velocity);
  const auto body_angle = imu.delta_angle.coordinates() - (state.gyro_bias * dt);
  const auto body_to_mid_ned = expMatrix(nav_rate * (-0.5 * dt)) * c_nb;
  const auto mid_body_to_ned = body_to_mid_ned * expMatrix(body_angle * 0.5);
  return {
    .dt = dt,
    .c_nb = c_nb,
    .nav_rate = nav_rate,
    .coriolis_rate = earth_rate + nav_rate,
    // NED turns too: C(k+1) = Exp(-ω_in dt) C(k) Exp(body_angle)
    .delta_angle = body_angle - (linalg::transpose(c_nb) * nav_rate * dt),
    .body_to_mid_ned = body_to_mid_ned,
    .mid_body_to_ned = mid_body_to_ned,
    // Δv is resolved in the body frame at the start, but the bias turns with the body: to second
    // order, it acts through the mid-interval frame
    .delta_velocity = (body_to_mid_ned * imu.delta_velocity.coordinates()) -
                      (mid_body_to_ned * state.accel_bias * dt),
  };
}

//-------------------------------------------------------------------------------------------------
/// Overwrites a 3x3 block of a state-sized matrix
template <StateBlock Row, StateBlock Col>
void setBlock(Covariance& mat, const Mat3& sub) {
  linalg::setSubmatrix<Row.index, Col.index>(mat, sub);
}

//-------------------------------------------------------------------------------------------------
/// @return Discrete process noise covariance Q for one IMU interval
auto processNoise(const ProcessNoise& noise, Seconds dt) -> Covariance {
  using namespace state;
  auto q_mat = Covariance{};
  const auto set = [&q_mat, dt](StateBlock block, double density) {
    setVariance(q_mat, block, density * density * dt.count());
  };
  // IMU noise enters attitude and velocity through C_nb. It is isotropic, so C_nb (σ² dt I) C_nbᵀ
  // = σ² dt I: no rotation needed.
  set(ATTITUDE, noise.gyro_noise);
  set(VELOCITY, noise.accel_noise);
  set(GYRO_BIAS, noise.gyro_bias_drift);
  set(ACCEL_BIAS, noise.accel_bias_drift);
  set(MAG_FIELD, noise.mag_field_drift);
  set(MAG_BIAS, noise.mag_bias_drift);
  return q_mat;
}

}  // namespace

//-------------------------------------------------------------------------------------------------
auto predictState(const NominalState& state, const ImuSample& imu) -> NominalState {
  const auto step = intervalOf(state, imu);
  const auto gravity =
      Vec3{ 0., 0., normalGravity(state.position.latitude, state.position.altitude) };
  const auto coriolis = linalg::cross(step.coriolis_rate, state.velocity);

  auto next = state;
  next.attitude = linalg::normalized(state.attitude * expQuaternion(step.delta_angle));
  next.velocity = state.velocity + step.delta_velocity + ((gravity - coriolis) * step.dt);
  // Trapezoidal integration of velocity, applied through the geodetic retraction
  next.position = displace(state.position, (state.velocity + next.velocity) * (step.dt / 2));
  return next;
}

//-------------------------------------------------------------------------------------------------
auto transitionMatrix(const NominalState& state, const ImuSample& imu,
                      const std::optional<GyroBiasJacobians>& gyro_bias_jacobians) -> Covariance {
  using namespace state;
  const auto step = intervalOf(state, imu);
  const auto dt = step.dt;
  const auto eye = linalg::identity<3>();
  // A bias error turns the body's rotation over the interval, Exp(Δθ'), to Exp(Δθ') Exp(A δb_g).
  // For a raw sample A = -J_r(Δθ') dt; a down-sampled one composed many, and carries its own.
  const auto bias_jacobians = gyro_bias_jacobians.value_or(GyroBiasJacobians{
      .attitude = rightJacobian(step.delta_angle) * -dt,
      .velocity = Mat3{},
  });

  auto f_mat = linalg::identity<SIZE>();
  // δθ' = (I - [ω_in]x dt) δθ + C_nb Exp(Δθ') A δb_g
  setBlock<ATTITUDE, ATTITUDE>(f_mat, eye - (skew(step.nav_rate) * dt));
  setBlock<ATTITUDE, GYRO_BIAS>(f_mat,
                                step.c_nb * expMatrix(step.delta_angle) * bias_jacobians.attitude);
  // δv' = δv - [C_nb Δv]x δθ - [2ω_ie + ω_en]x δv dt - C_nb δb_a dt
  const auto f_v_theta = -skew(step.delta_velocity);
  const auto f_v_v = eye - (skew(step.coriolis_rate) * dt);
  // The bias acts through the mid-interval body frame, which a gyro bias error also turns. A
  // down-sampled increment depends on the gyro bias too, through the rotations that combined it.
  const auto f_v_ba = step.mid_body_to_ned * -dt;
  const auto f_v_bg = (step.mid_body_to_ned * skew(state.accel_bias) * (-0.5 * dt * dt)) +
                      (step.body_to_mid_ned * bias_jacobians.velocity);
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
auto predictCovariance(const Covariance& covariance, const NominalState& state,
                       const ImuSample& imu, const ProcessNoise& noise,
                       const std::optional<GyroBiasJacobians>& gyro_bias_jacobians) -> Covariance {
  const auto f_mat = transitionMatrix(state, imu, gyro_bias_jacobians);
  auto predicted =
      (f_mat * covariance * linalg::transpose(f_mat)) + processNoise(noise, imu.delta_time);
  symmetrise(predicted);
  return predicted;
}

}  // namespace grape::ekf
