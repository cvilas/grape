//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "grape/ekf/state.h"

namespace grape::ekf {

//=================================================================================================
// Measurement update. See docs/ekf_primer.md, section 6.
//
// Every observation, scalar or vector, is fused as a sequence of scalar updates. Measurement
// noise is independent between components, so this equals the batch update and needs no matrix
// inversion.
//=================================================================================================

/// One linearised scalar measurement z = h(x) + ν, ν ~ N(0, variance)
struct ScalarObservation {
  StateVector jacobian;     //!< H = ∂h(x ⊞ δx)/∂δx at δx = 0 (a row, stored as a column)
  double innovation{ 0. };  //!< y = z - h(x), the measurement minus its prediction
  double variance{ 0. };    //!< R (> 0)
};

/// Outcome of fusing an observation
enum class FusionStatus : std::uint8_t {
  Fused,             //!< Covariance updated; apply the returned correction to the nominal state
  Rejected,          //!< An innovation failed its consistency gate. Nothing changed.
  NumericalFailure,  //!< The innovation variance was not consistent with P. Nothing changed.
};

/// Result of fuse()
struct FusionResult {
  FusionStatus status{ FusionStatus::Rejected };
  StateVector correction;       //!< δx to inject into the nominal state (zero unless Fused)
  double max_test_ratio{ 0. };  //!< Largest normalised innovation squared over the gate (see
                                //!< testRatio())
};

/// @return Innovation variance S = H P Hᵀ + R
[[nodiscard]] auto innovationVariance(const Covariance& covariance, const ScalarObservation& obs)
    -> double;

/// @return Innovation test ratio y² / (γ² S): a squared Mahalanobis distance normalised so that
/// values above 1 fail a γ-sigma gate
/// @param gate γ, in standard deviations (> 0)
[[nodiscard]] auto testRatio(const Covariance& covariance, const ScalarObservation& obs,
                             double gate) -> double;

/// Fuses the components of one observation, sequentially:
///
/// 1. All components are gated against the prior. If any fails, nothing is fused. If P is not a
///    valid covariance, nothing is fused and the result says so.
/// 2. Each component updates the covariance with the Joseph form, which stays valid when gains are
///    masked. Its innovation is corrected to first order for the correction accumulated from the
///    components before it.
/// 3. The accumulated correction is returned, to be injected once into the nominal state.
///
/// Without a mask the result does not depend on the order of the components: it is the batch
/// update. With one it does, a little: each masked gain is sub-optimal, given the components
/// before it. The Joseph form keeps P the covariance of the estimate that results, in any order,
/// so the filter stays consistent. A joint masked update would be order free; PX4 also fuses
/// sequentially.
///
/// @param covariance P, updated in place only when the result is FusionStatus::Fused
/// @param observations Components, all linearised at the same (prior) nominal state
/// @param gate Innovation gate γ, in standard deviations (> 0)
/// @param mask Elements of δx the update may correct. Unselected elements keep their value and
/// variance, but their uncertainty is still accounted for (Schmidt-Kalman 'consider' states).
[[nodiscard]] auto fuse(Covariance& covariance, std::span<const ScalarObservation> observations,
                        double gate, const StateMask& mask = ALL_STATES) -> FusionResult;

/// Updates P for a reset of element `index` of the nominal state to agree with an observation, as
/// when a sensor that was rejected for too long is trusted again. The caller moves the nominal
/// state by innovation / H_i. The error left in element i is what the other states in H contribute,
/// plus measurement noise:
///
///   δx_i ← δx_i - (H δx + ν) / H_i,  so  P ← A P Aᵀ + (R / H_i²) e_i e_iᵀ,  A = I - e_i H / H_i
///
/// For an observation of element i alone (H = e_i) this is the usual reset: element i becomes
/// uncorrelated, with variance R. Otherwise it keeps the correlations it should: a heading reset
/// from a tilted antenna baseline inherits the tilt uncertainty. O(n²).
/// Precondition: H_i is not zero.
void resetToObservation(Covariance& covariance, std::size_t index, const ScalarObservation& obs);

}  // namespace grape::ekf
