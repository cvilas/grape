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
/// Joseph-form covariance update for one scalar observation with gain K:
///   P+ = (I - K H) P (I - K H)ᵀ + K R Kᵀ
/// valid for any K, including the masked (sub-optimal) gains of a partial update. Evaluated in
/// O(n²) without forming I - K H (Bierman 1977):
///   A = P - K (P Hᵀ)ᵀ          (= (I - K H) P)
///   P+ = A - (A Hᵀ) Kᵀ + R K Kᵀ
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void josephUpdate(Covariance& cov, const StateVector& gain, const StateVector& cov_h,
                  const StateVector& jacobian, double variance) {
  static constexpr auto SIZE = state::SIZE;
  static constexpr auto HALF = 0.5;
  auto a_mat = cov;
  for (auto row = 0UZ; row < SIZE; ++row) {
    for (auto col = 0UZ; col < SIZE; ++col) {
      a_mat(row, col) -= gain(row) * cov_h(col);
    }
  }
  const auto a_h = a_mat * jacobian;
  for (auto row = 0UZ; row < SIZE; ++row) {
    for (auto col = 0UZ; col < SIZE; ++col) {
      cov(row, col) = a_mat(row, col) - (a_h(row) * gain(col)) + (variance * gain(row) * gain(col));
    }
  }
  // Exact symmetry: the two triangles differ by round-off only
  for (auto row = 0UZ; row < SIZE; ++row) {
    for (auto col = row + 1UZ; col < SIZE; ++col) {
      const auto mean = HALF * (cov(row, col) + cov(col, row));
      cov(row, col) = mean;
      cov(col, row) = mean;
    }
  }
}

//-------------------------------------------------------------------------------------------------
/// @return false if S = H P Hᵀ + R is inconsistent with a valid P (H P Hᵀ < 0, or not finite)
auto isValid(double innovation_variance, const ScalarObservation& obs) -> bool {
  return (obs.variance > 0.) && (innovation_variance >= obs.variance);
}

}  // namespace

//-------------------------------------------------------------------------------------------------
auto innovationVariance(const Covariance& covariance, const ScalarObservation& obs) -> double {
  return linalg::dot(obs.jacobian, covariance * obs.jacobian) + obs.variance;
}

//-------------------------------------------------------------------------------------------------
auto testRatio(const Covariance& covariance, const ScalarObservation& obs, double gate) -> double {
  return (obs.innovation * obs.innovation) / (gate * gate * innovationVariance(covariance, obs));
}

//-------------------------------------------------------------------------------------------------
auto fuse(Covariance& covariance, std::span<const ScalarObservation> observations, double gate,
          const StateMask& mask) -> FusionResult {
  auto result = FusionResult{};

  // 1. Gate every component against the prior, so acceptance does not depend on fusion order. A
  // ratio is meaningless if P is not a valid covariance: check that first.
  for (const auto& obs : observations) {
    const auto innov_var = innovationVariance(covariance, obs);
    if (!isValid(innov_var, obs)) {
      result.status = FusionStatus::NumericalFailure;
      return result;
    }
    const auto ratio = (obs.innovation * obs.innovation) / (gate * gate * innov_var);
    // A NaN ratio (non-finite input) counts as an infinite one, so it always fails the gate
    result.max_test_ratio = std::max(
        result.max_test_ratio, (ratio >= 0.) ? ratio : std::numeric_limits<double>::infinity());
  }
  if (!(result.max_test_ratio <= 1.)) {
    result.status = FusionStatus::Rejected;
    return result;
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
    josephUpdate(cov, gain, cov_h, obs.jacobian, obs.variance);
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
  // Expanding A P Aᵀ: row and column i lose (P Hᵀ) / H_i; element (i, i) becomes
  // P_ii - 2 (P Hᵀ)_i / H_i + (H P Hᵀ + R) / H_i²
  const auto h_i = obs.jacobian(index);
  const auto cov_h = covariance * obs.jacobian;
  const auto innov_var = linalg::dot(obs.jacobian, cov_h) + obs.variance;
  const auto diagonal =
      covariance(index, index) - (2. * cov_h(index) / h_i) + (innov_var / (h_i * h_i));
  for (auto j = 0UZ; j < state::SIZE; ++j) {
    covariance(index, j) -= cov_h(j) / h_i;
    covariance(j, index) = covariance(index, j);
  }
  covariance(index, index) = diagonal;
}

}  // namespace grape::ekf
