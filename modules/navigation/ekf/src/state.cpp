//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/ekf/state.h"

#include "grape/ekf/geodesy.h"

namespace grape::ekf {

//-------------------------------------------------------------------------------------------------
auto inject(const NominalState& state, const StateVector& error) -> NominalState {
  using namespace state;
  return {
    .attitude = linalg::normalized(expQuaternion(block<ATTITUDE>(error)) * state.attitude),
    .velocity = state.velocity + block<VELOCITY>(error),
    .position = displace(state.position, block<POSITION>(error)),
    .gyro_bias = state.gyro_bias + block<GYRO_BIAS>(error),
    .accel_bias = state.accel_bias + block<ACCEL_BIAS>(error),
    .mag_field = state.mag_field + block<MAG_FIELD>(error),
    .mag_bias = state.mag_bias + block<MAG_BIAS>(error),
  };
}

//-------------------------------------------------------------------------------------------------
auto difference(const NominalState& to, const NominalState& from) -> StateVector {
  using namespace state;
  auto error = StateVector{};
  const auto set = [&error](StateBlock block, const Vec3& value) {
    for (auto i = 0UZ; i < block.size; ++i) {
      error(block.index + i) = value(i);
    }
  };
  // C_to = Exp(δθ) C_from  =>  δθ = Log(C_to C_fromᵀ)
  set(ATTITUDE, logQuaternion(to.attitude * linalg::conjugate(from.attitude)));
  set(VELOCITY, to.velocity - from.velocity);
  set(POSITION, displacementNed(from.position, to.position));
  set(GYRO_BIAS, to.gyro_bias - from.gyro_bias);
  set(ACCEL_BIAS, to.accel_bias - from.accel_bias);
  set(MAG_FIELD, to.mag_field - from.mag_field);
  set(MAG_BIAS, to.mag_bias - from.mag_bias);
  return error;
}

}  // namespace grape::ekf
