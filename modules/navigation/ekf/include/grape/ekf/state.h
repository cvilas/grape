//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <bitset>
#include <cstddef>

#include "grape/ekf/so3.h"
#include "grape/ekf/types.h"

namespace grape::ekf {

//=================================================================================================
// The filter state, in two parts (docs/ekf_primer.md, section 3):
//
// - The nominal state x is the best estimate. It is propagated with the full nonlinear model and
//   lives on its natural manifold: a unit quaternion for attitude, geodetic coordinates for
//   position.
// - The error state δx is a small vector in R^21 with x_true = x ⊞ δx. The filter estimates δx (and
//   its covariance P), injects it into x after each update, and resets it to zero.
//=================================================================================================

/// A contiguous block of the error state
struct StateBlock {
  std::size_t index;  //!< First element
  std::size_t size;   //!< Number of elements
};

/// Layout of the error state δx. Each block is 3 elements, resolved in the frame noted.
namespace state {
inline constexpr auto ATTITUDE = StateBlock{ .index = 0, .size = 3 };     //!< δθ, NED (rad)
inline constexpr auto VELOCITY = StateBlock{ .index = 3, .size = 3 };     //!< δv, NED (m/s)
inline constexpr auto POSITION = StateBlock{ .index = 6, .size = 3 };     //!< δp, NED (m)
inline constexpr auto GYRO_BIAS = StateBlock{ .index = 9, .size = 3 };    //!< δb_g, body (rad/s)
inline constexpr auto ACCEL_BIAS = StateBlock{ .index = 12, .size = 3 };  //!< δb_a, body (m/s²)
inline constexpr auto MAG_FIELD = StateBlock{ .index = 15, .size = 3 };   //!< δm_n, NED (T)
inline constexpr auto MAG_BIAS = StateBlock{ .index = 18, .size = 3 };    //!< δm_b, body (T)
inline constexpr auto SIZE = 21UZ;                                        //!< Dimension of δx

/// Index of the heading (rotation about down) component of δθ
inline constexpr auto HEADING = ATTITUDE.index + 2UZ;
}  // namespace state

using StateVector = linalg::Vector<state::SIZE>;
using Covariance = linalg::Matrix<state::SIZE, state::SIZE>;

/// Selects error-state elements. A measurement update corrects only the selected elements (a
/// partial or Schmidt-Kalman update; see kalman_update.h).
using StateMask = std::bitset<state::SIZE>;

/// @return Mask with every element of the given blocks set
template <typename... Blocks>
constexpr auto maskOf(Blocks... blocks) -> StateMask {
  auto mask = StateMask{};
  const auto set = [&mask](StateBlock block) {
    for (auto i = block.index; i < block.index + block.size; ++i) {
      mask.set(i);
    }
  };
  (set(blocks), ...);
  return mask;
}

/// Mask that selects every element of δx
inline constexpr auto ALL_STATES = StateMask{}.set();

//=================================================================================================
/// The nominal state
struct NominalState {
  Quat attitude;      //!< q_nb: rotationMatrix(attitude) = C_nb, body to NED
  Vec3 velocity;      //!< v_n: velocity of the IMU relative to the Earth, NED (m/s)
  Geodetic position;  //!< Position of the IMU
  Vec3 gyro_bias;     //!< b_g: subtracted from gyro readings, body (rad/s)
  Vec3 accel_bias;    //!< b_a: subtracted from accelerometer readings, body (m/s²)
  Vec3 mag_field;     //!< m_n: Earth magnetic field, NED (T)
  Vec3 mag_bias;      //!< m_b: hard-iron offset added to magnetometer readings, body (T)
};

/// @return C_nb of the nominal state
inline auto rotation(const NominalState& state) -> Mat3 {
  return linalg::rotationMatrix(state.attitude);
}

/// @return 3-element block of a state vector
template <StateBlock Block>
constexpr auto block(const StateVector& vec) -> Vec3 {
  static_assert(Block.size == 3UZ);
  return Vec3{ vec(Block.index), vec(Block.index + 1UZ), vec(Block.index + 2UZ) };
}

/// @return Nominal state with an error state injected: x ⊞ δx (docs/ekf_primer.md, section 3.3).
/// Attitude is corrected multiplicatively on the left (C_nb ← Exp(δθ) C_nb), position through the
/// geodetic retraction, everything else additively.
[[nodiscard]] auto inject(const NominalState& state, const StateVector& error) -> NominalState;

/// @return Error state that takes `from` to `to`: to ⊟ from, so that inject(from, δx) ≈ to.
/// The inverse of inject(), exact for attitude and the additive states, first order for position.
[[nodiscard]] auto difference(const NominalState& to, const NominalState& from) -> StateVector;

}  // namespace grape::ekf
