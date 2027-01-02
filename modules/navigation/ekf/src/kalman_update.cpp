//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/ekf/kalman_update.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace grape::ekf {

namespace {

//-------------------------------------------------------------------------------------------------
/// mat ← mat + lhs rhsᵀ
void addOuterProduct(Covariance& mat, const StateVector& lhs, const StateVector& rhs) {
  for (auto row = 0UZ; row < state::SIZE; ++row) {
    for (auto col = 0UZ; col < state::SIZE; ++col) {
      mat(row, col) += lhs(row) * rhs(col);
    }
  }
}

//-------------------------------------------------------------------------------------------------
/// Joseph-form covariance update for one scalar observation with gain K:
///   P+ = (I - K H) P (I - K H)ᵀ + K R Kᵀ
/// valid for any K, including the masked (sub-optimal) gains of a partial update. Evaluated in
/// O(n²) without forming I - K H (Bierman 1977):
///   A = P - K (P Hᵀ)ᵀ          (= (I - K H) P)
///   P+ = A + (R K - A Hᵀ) Kᵀ
/// Substituting A into P+ saves a step, but loses precision when R is far smaller than H P Hᵀ.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void josephUpdate(Covariance& cov, const StateVector& gain, const StateVector& cov_h,
                  const ScalarObservation& obs) {
  addOuterProduct(cov, -gain, cov_h);
  addOuterProduct(cov, (gain * obs.variance) - (cov * obs.jacobian), gain);
  symmetrise(cov);
}

//-------------------------------------------------------------------------------------------------
/// @return false if S = H P Hᵀ + R is inconsistent with a valid P (H P Hᵀ < 0, or not finite)
auto isValid(double innovation_variance, const ScalarObservation& obs) -> bool {
  return (obs.variance > 0.) && (innovation_variance >= obs.variance);
}

}  // namespace

//-------------------------------------------------------------------------------------------------
auto fuse(Covariance& covariance, std::span<const ScalarObservation> observations, double gate,
          const StateMask& mask) -> FusionResult {
  auto result = FusionResult{};

  // 1. Gate every component against the prior, so acceptance does not depend on fusion order. A
  // ratio is meaningless if P is not a valid covariance: check that first.
  for (const auto& obs : observations) {
    const auto innov_var = linalg::dot(obs.jacobian, covariance * obs.jacobian) + obs.variance;
    if (!isValid(innov_var, obs)) {
      result.status = FusionStatus::NumericalFailure;
      return result;
    }
    const auto ratio = (obs.innovation * obs.innovation) / (gate * gate * innov_var);
    // A NaN ratio (non-finite input) counts as an infinite one, so it always fails the gate
    result.max_test_ratio = std::max(
        result.max_test_ratio, (ratio >= 0.) ? ratio : std::numeric_limits<double>::infinity());
  }
  if (result.max_test_ratio > 1.) {
    return result;  // Rejected
  }

  // 2. Sequential scalar updates on a copy, committed only if all succeed
  auto cov = covariance;
  auto correction = StateVector{};
  for (const auto& obs : observations) {
    const auto cov_h = cov * obs.jacobian;
    const auto innov_var = linalg::dot(obs.jacobian, cov_h) + obs.variance;
    if (!isValid(innov_var, obs)) {
      result.status = FusionStatus::NumericalFailure;
      return result;
    }
    auto gain = StateVector{};
    for (auto i = 0UZ; i < state::SIZE; ++i) {
      gain(i) = mask.test(i) ? cov_h(i) / innov_var : 0.;
    }
    // Innovation at the state corrected by the components fused so far, to first order
    const auto innovation = obs.innovation - linalg::dot(obs.jacobian, correction);
    correction = correction + (gain * innovation);
    josephUpdate(cov, gain, cov_h, obs);
  }

  if (!linalg::detail::isFinite(cov) || !linalg::detail::isFinite(correction)) {
    result.status = FusionStatus::NumericalFailure;
    return result;
  }
  covariance = cov;
  result.status = FusionStatus::Fused;
  result.correction = correction;
  return result;
}

//-------------------------------------------------------------------------------------------------
void resetToObservation(Covariance& covariance, std::size_t index, const ScalarObservation& obs) {
  // A P Aᵀ, written with the other states alone: P_ii would swamp a small R
  auto others = obs.jacobian;
  others(index) = 0.;
  const auto h_i = obs.jacobian(index);
  const auto cov_h = covariance * others;
  for (auto j = 0UZ; j < state::SIZE; ++j) {
    covariance(index, j) = -cov_h(j) / h_i;
    covariance(j, index) = covariance(index, j);
  }
  covariance(index, index) = (linalg::dot(others, cov_h) + obs.variance) / (h_i * h_i);
}

}  // namespace grape::ekf
