//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <array>
#include <cmath>
#include <limits>
#include <random>

#include "catch2/catch_approx.hpp"
#include "catch2/catch_test_macros.hpp"
#include "grape/ekf/kalman_update.h"
#include "test_helpers.h"

namespace {

using Catch::Approx;
using grape::ekf::Covariance;
using grape::ekf::FusionStatus;
using grape::ekf::ScalarObservation;
using grape::ekf::StateVector;
using grape::ekf::test::checkNear;
namespace ekf = grape::ekf;
namespace linalg = grape::linalg;

// Fixed seeds keep the tests reproducible
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,cert-msc32-c,cert-msc51-cpp,bugprone-random-generator-seed)

constexpr auto SIZE = ekf::state::SIZE;
constexpr auto NO_GATE = 1e9;

//-------------------------------------------------------------------------------------------------
/// A random, well-conditioned covariance: A Aᵀ + I/10
auto randomCovariance(std::mt19937_64& rng) -> Covariance {
  auto dist = std::uniform_real_distribution<double>{ -0.5, 0.5 };
  auto a_mat = Covariance{};
  for (auto row = 0UZ; row < SIZE; ++row) {
    for (auto col = 0UZ; col < SIZE; ++col) {
      a_mat(row, col) = dist(rng);
    }
  }
  return (a_mat * linalg::transpose(a_mat)) + (linalg::identity<SIZE>() * 0.1);
}

//-------------------------------------------------------------------------------------------------
auto randomObservation(std::mt19937_64& rng) -> ScalarObservation {
  auto dist = std::uniform_real_distribution<double>{ -1., 1. };
  auto obs = ScalarObservation{};
  for (auto i = 0UZ; i < SIZE; ++i) {
    obs.jacobian(i) = dist(rng);
  }
  obs.innovation = dist(rng);
  obs.variance = 0.5;
  return obs;
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A measurement far more precise than the prior keeps its precision",
          "[ekf][kalman_update]") {
  // A lone state measured with variance R has variance P R / (P + R) afterwards
  static constexpr auto PRIOR = 1.;
  static constexpr auto NOISE = 1e-14;
  auto cov = linalg::identity<SIZE>() * PRIOR;
  auto obs = ScalarObservation{};
  obs.jacobian(0) = 1.;
  obs.variance = NOISE;
  REQUIRE(ekf::fuse(cov, std::array{ obs }, NO_GATE).status == FusionStatus::Fused);
  CHECK(cov(0, 0) == Approx(PRIOR * NOISE / (PRIOR + NOISE)).epsilon(1e-3).margin(0.));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Sequential scalar updates equal the batch vector update", "[ekf][kalman_update]") {
  // With independent measurement noise, fusing components one at a time is exact
  auto rng = std::mt19937_64{ 2 };
  const auto prior = randomCovariance(rng);
  const auto obs = std::array{ randomObservation(rng), randomObservation(rng) };

  auto cov = prior;
  const auto result = ekf::fuse(cov, obs, NO_GATE);
  REQUIRE(result.status == FusionStatus::Fused);

  // Batch: S = H P Hᵀ + R, K = P Hᵀ S⁻¹, δx = K y, P+ = (I - K H) P
  auto h_mat = linalg::Matrix<2, SIZE>{};
  for (auto i = 0UZ; i < SIZE; ++i) {
    h_mat(0, i) = obs.at(0).jacobian(i);
    h_mat(1, i) = obs.at(1).jacobian(i);
  }
  const auto r_mat = linalg::identity<2>() * obs.at(0).variance;
  const auto innov = linalg::Vector<2>{ obs.at(0).innovation, obs.at(1).innovation };
  const auto s_inv = linalg::inverse((h_mat * prior * linalg::transpose(h_mat)) + r_mat);
  REQUIRE(s_inv.has_value());
  const auto gain = prior * linalg::transpose(h_mat) *
                    s_inv.value();  // NOLINT(bugprone-unchecked-optional-access)
  checkNear(result.correction, gain * innov, 1e-12);
  checkNear(cov, (linalg::identity<SIZE>() - (gain * h_mat)) * prior, 1e-12);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Masked states keep their value and variance", "[ekf][kalman_update]") {
  // Schmidt-Kalman 'consider' states: their uncertainty is used, but they are not corrected
  auto rng = std::mt19937_64{ 4 };
  const auto prior = randomCovariance(rng);
  const auto obs = randomObservation(rng);
  const auto mask = ekf::maskOf(ekf::state::VELOCITY, ekf::state::POSITION);

  auto cov = prior;
  const auto result = ekf::fuse(cov, std::array{ obs }, NO_GATE, mask);
  REQUIRE(result.status == FusionStatus::Fused);
  for (auto i = 0UZ; i < SIZE; ++i) {
    INFO("state " << i);
    if (mask.test(i)) {
      CHECK(cov(i, i) < prior(i, i));
    } else {
      CHECK(result.correction(i) == 0.);
      CHECK(cov(i, i) == Approx(prior(i, i)).epsilon(1e-12));
    }
  }
  checkNear(cov, linalg::transpose(cov), 0.);

  // The definition, which holds for any gain: P+ = (I - K H) P (I - K H)ᵀ + K R Kᵀ
  const auto gain = result.correction / obs.innovation;
  const auto a_mat = linalg::identity<SIZE>() - (gain * linalg::transpose(obs.jacobian));
  checkNear(cov,
            (a_mat * prior * linalg::transpose(a_mat)) +
                (gain * linalg::transpose(gain) * obs.variance),
            1e-12);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("An outlier is rejected and changes nothing", "[ekf][kalman_update]") {
  auto rng = std::mt19937_64{ 5 };
  const auto prior = randomCovariance(rng);
  auto obs = randomObservation(rng);
  const auto sigma = std::sqrt(linalg::dot(obs.jacobian, prior * obs.jacobian) + obs.variance);

  static constexpr auto GATE = 3.;
  obs.innovation = 2.9 * sigma;
  auto cov = prior;
  CHECK(ekf::fuse(cov, std::array{ obs }, GATE).status == FusionStatus::Fused);

  obs.innovation = 3.1 * sigma;
  cov = prior;
  const auto result = ekf::fuse(cov, std::array{ obs }, GATE);
  CHECK(result.status == FusionStatus::Rejected);
  CHECK(result.max_test_ratio == Approx(3.1 * 3.1 / 9.));
  checkNear(cov, prior, 0.);

  obs.innovation = std::numeric_limits<double>::quiet_NaN();
  CHECK(ekf::fuse(cov, std::array{ obs }, GATE).status == FusionStatus::Rejected);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A reset to an observation keeps the correlations it should", "[ekf][kalman_update]") {
  auto rng = std::mt19937_64{ 6 };
  const auto prior = randomCovariance(rng);
  const auto obs = randomObservation(rng);
  static constexpr auto INDEX = 2UZ;
  const auto h_i = obs.jacobian(INDEX);

  // The definition: P ← A P Aᵀ + (R / H_i²) e_i e_iᵀ, with A = I - e_i H / H_i
  auto a_mat = linalg::identity<SIZE>();
  for (auto j = 0UZ; j < SIZE; ++j) {
    a_mat(INDEX, j) -= obs.jacobian(j) / h_i;
  }
  auto noise = Covariance{};
  noise(INDEX, INDEX) = obs.variance / (h_i * h_i);
  auto cov = prior;
  ekf::resetToObservation(cov, INDEX, obs);
  checkNear(cov, (a_mat * prior * linalg::transpose(a_mat)) + noise, 1e-9);
  checkNear(cov, linalg::transpose(cov), 0.);

  // An observation of the element alone leaves it uncorrelated, with the measurement's variance,
  // however small that is
  auto direct = ScalarObservation{};
  direct.jacobian(INDEX) = 1.;
  direct.variance = 1e-14;
  cov = prior;
  cov(INDEX, INDEX) = 1e4;
  ekf::resetToObservation(cov, INDEX, direct);
  for (auto j = 0UZ; j < SIZE; ++j) {
    INFO("element " << j);
    CHECK(cov(INDEX, j) == Approx((j == INDEX) ? direct.variance : 0.).epsilon(0.).margin(0.));
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A covariance that is not positive definite is detected", "[ekf][kalman_update]") {
  auto cov = linalg::identity<SIZE>();
  cov(0, 0) = -1.;
  const auto before = cov;
  auto obs = ScalarObservation{};
  obs.jacobian(0) = 1.;
  obs.variance = 0.1;
  // Whatever the innovation: the gate must not mistake the negative variance for an outlier
  for (const auto innovation : { 0., 1. }) {
    obs.innovation = innovation;
    CHECK(ekf::fuse(cov, std::array{ obs }, 3.).status == FusionStatus::NumericalFailure);
    checkNear(cov, before, 0.);
  }
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,cert-msc32-c,cert-msc51-cpp,bugprone-random-generator-seed)

}  // namespace
