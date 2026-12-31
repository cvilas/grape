//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <numbers>
#include <vector>

#include "catch2/catch_approx.hpp"
#include "catch2/catch_test_macros.hpp"
#include "grape/splat/math.h"
#include "grape/splat/splat.h"

namespace {

using Catch::Approx;
using grape::splat::Covariance;
using grape::splat::isPointCloud;
using grape::splat::Quat;
using grape::splat::Splat;
using grape::splat::Vec3;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

//-------------------------------------------------------------------------------------------------
constexpr auto makeSplat(const Vec3& scale, const Quat& rotation = {}) -> Splat {
  return { .position = {}, .scale = scale, .rotation = rotation, .color = {} };
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Covariance follows splat scale and rotation", "[splat]") {
  constexpr auto SCALE = Vec3{ 1.F, 2.F, 3.F };
  STATIC_REQUIRE(covariance(makeSplat(SCALE)) == Covariance{ 1.F, 0.F, 0.F, 4.F, 0.F, 9.F });

  // 90 deg about Z maps local X to world Y
  const auto rotation =
      Quat::fromAxisAngle(Vec3{ 0.F, 0.F, 1.F }, 0.5F * std::numbers::pi_v<float>);
  const auto cov = covariance(makeSplat(SCALE, rotation));
  CHECK(cov.at(0) == Approx(4.F));
  CHECK(cov.at(1) == Approx(0.F).margin(1e-5));
  CHECK(cov.at(3) == Approx(1.F));
  CHECK(cov.at(5) == Approx(9.F));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Point clouds are scenes of zero scale splats", "[splat]") {
  auto splats = std::vector{ makeSplat({}) };
  CHECK(isPointCloud(splats));
  splats.push_back(makeSplat(Vec3{ 0.F, 0.F, 0.1F }));
  CHECK_FALSE(isPointCloud(splats));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Scene bounds ignore far outliers", "[splat]") {
  auto positions = std::vector<Vec3>{};
  for (auto i = -10; i <= 10; ++i) {
    positions.emplace_back(static_cast<float>(i), 5.F, 0.F);
  }
  positions.emplace_back(1000.F, 5.F, 0.F);
  const auto bounds = grape::splat::computeBounds(positions);
  CHECK(bounds.center == Vec3{ 1.F, 5.F, 0.F });
  CHECK(bounds.radius == Approx(6.F));

  CHECK(grape::splat::computeBounds({}).radius == Approx(0.F));
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
