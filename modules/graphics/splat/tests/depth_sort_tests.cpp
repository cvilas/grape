//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <algorithm>
#include <cstdint>
#include <limits>
#include <vector>

#include "catch2/catch_test_macros.hpp"
#include "grape/splat/depth_sort.h"
#include "grape/splat/examiner_camera.h"

namespace {

using grape::splat::DepthSorter;
using grape::splat::ExaminerCamera;
using grape::splat::Mat4;
using grape::splat::ORIGIN;
using grape::splat::Vec3;
using Order = std::vector<std::uint32_t>;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

//-------------------------------------------------------------------------------------------------
auto sorted(const std::vector<Vec3>& positions, const Mat4& view = {}) -> Order {
  auto sorter = DepthSorter{};
  const auto order = sorter.sort(positions, view);
  return { order.begin(), order.end() };
}

//-------------------------------------------------------------------------------------------------
/// @return Position at a depth from the identity view: camera at origin looking along -Z
constexpr auto atDepth(float depth) -> Vec3 {
  return Vec3{ 0.F, 0.F, -depth };
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Splats are ordered farthest first", "[depth_sort]") {
  CHECK(sorted({ atDepth(2.F), atDepth(10.F), Vec3{ 3.F, 0.F, -5.F }, atDepth(1.F) }) ==
        Order{ 1, 2, 0, 3 });
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Splats behind the camera or not at a finite depth are dropped", "[depth_sort]") {
  constexpr auto INF = std::numeric_limits<float>::infinity();
  constexpr auto NOT_A_NUMBER = std::numeric_limits<float>::quiet_NaN();
  CHECK(sorted({ atDepth(-2.F), atDepth(3.F), atDepth(0.F), atDepth(INF),
                 atDepth(NOT_A_NUMBER) }) == Order{ 1 });
  CHECK(sorted({ atDepth(-1.F) }).empty());
  CHECK(sorted({}).empty());
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Sort order follows the camera", "[depth_sort]") {
  const auto positions = std::vector{ atDepth(-1.F), atDepth(1.F) };
  auto camera = ExaminerCamera{};
  camera.viewAll(ORIGIN, 1.F, Vec3{ 0.F, 1.F, 0.F });  // camera on +Z axis
  CHECK(sorted(positions, camera.viewMatrix()) == Order{ 1, 0 });
  camera.viewAll(ORIGIN, 1.F, Vec3{ 0.F, -1.F, 0.F });  // camera on -Z axis
  CHECK(sorted(positions, camera.viewMatrix()) == Order{ 0, 1 });
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Large scenes sort the same as small ones, with reused memory", "[depth_sort]") {
  // Enough splats for more chunks than threads. Depths repeat, so buckets hold many splats each.
  auto positions = std::vector<Vec3>(500'000);
  for (auto i = 0UZ; i < positions.size(); ++i) {
    positions.at(i) = atDepth(1.F + static_cast<float>(i % 1000));
  }
  auto sorter = DepthSorter{};
  for (auto pass = 0; pass < 2; ++pass) {
    const auto order = sorter.sort(positions, {});
    REQUIRE(order.size() == positions.size());
    // Farthest first, and within equal depth, in index order
    CHECK(std::ranges::is_sorted(order, [&](std::uint32_t ia, std::uint32_t ib) {
      const auto da = positions.at(ia)(2);
      const auto db = positions.at(ib)(2);
      return (da < db) or (not(db < da) and ia < ib);
    }));
  }
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
