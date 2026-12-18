//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <random>

#include "catch2/catch_approx.hpp"
#include "catch2/catch_test_macros.hpp"
#include "grape/ekf/state.h"

namespace grape::ekf::test {

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

//-------------------------------------------------------------------------------------------------
template <std::size_t R, std::size_t C>
inline void checkNear(const linalg::Matrix<R, C>& actual, const linalg::Matrix<R, C>& expected,
                      double tol) {
  for (auto row = 0UZ; row < R; ++row) {
    for (auto col = 0UZ; col < C; ++col) {
      INFO("element (" << row << ", " << col << ")");
      CHECK(actual(row, col) == Catch::Approx(expected(row, col)).margin(tol));
    }
  }
}

//-------------------------------------------------------------------------------------------------
inline auto randomVector(std::mt19937_64& rng, double scale) -> Vec3 {
  auto dist = std::uniform_real_distribution<double>{ -scale, scale };
  return Vec3{ dist(rng), dist(rng), dist(rng) };
}

//-------------------------------------------------------------------------------------------------
/// A state with every element non-trivial, so that no Jacobian term hides behind a zero
inline auto typicalState() -> NominalState {
  return {
    .attitude = linalg::normalized(Quat{ .x = 0.1, .y = -0.2, .z = 0.3, .w = 0.9 }),
    .velocity = Vec3{ 12., -5., 1.5 },
    .position = Geodetic{ .latitude = 0.9, .longitude = -0.05, .altitude = 120. },
    .gyro_bias = Vec3{ 0.01, -0.02, 0.005 },
    .accel_bias = Vec3{ 0.1, 0.05, -0.08 },
    .mag_field = Vec3{ 1.8e-5, -1e-6, 4.5e-5 },
    .mag_bias = Vec3{ 2e-6, -3e-6, 1e-6 },
  };
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace grape::ekf::test
