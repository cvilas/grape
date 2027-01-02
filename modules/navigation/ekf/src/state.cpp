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
  // C_to = Exp(δθ) C_from  =>  δθ = Log(C_to C_fromᵀ)
  setBlock<ATTITUDE>(error, logQuaternion(to.attitude * linalg::conjugate(from.attitude)));
  setBlock<VELOCITY>(error, to.velocity - from.velocity);
  setBlock<POSITION>(error, displacementNed(from.position, to.position));
  setBlock<GYRO_BIAS>(error, to.gyro_bias - from.gyro_bias);
  setBlock<ACCEL_BIAS>(error, to.accel_bias - from.accel_bias);
  setBlock<MAG_FIELD>(error, to.mag_field - from.mag_field);
  setBlock<MAG_BIAS>(error, to.mag_bias - from.mag_bias);
  return error;
}

}  // namespace grape::ekf
