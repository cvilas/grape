//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <algorithm>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "catch2/catch_test_macros.hpp"
#include "grape/splat/depth_sort.h"
#include "grape/splat/examiner_camera.h"

namespace {

using grape::splat::ExaminerCamera;
using grape::splat::ORIGIN;
using grape::splat::Vec3;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

//-------------------------------------------------------------------------------------------------
auto sortBackToFront(std::span<const Vec3> positions, const grape::splat::Mat4& view)
    -> std::vector<std::uint32_t> {
  return grape::splat::DepthSorter{}.sort(positions, view);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Splats are ordered farthest first", "[depth_sort]") {
  // Identity view: camera at origin looking along -Z
  const auto positions = std::vector<Vec3>{
    Vec3{ 0.F, 0.F, -2.F },
    Vec3{ 0.F, 0.F, -10.F },
    Vec3{ 3.F, 0.F, -5.F },
    Vec3{ 0.F, 0.F, -1.F },
  };
  CHECK(sortBackToFront(positions, {}) == std::vector<std::uint32_t>{ 1, 2, 0, 3 });
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Splats behind the camera are culled", "[depth_sort]") {
  const auto positions = std::vector<Vec3>{
    Vec3{ 0.F, 0.F, 2.F },
    Vec3{ 0.F, 0.F, -3.F },
    Vec3{ 0.F, 0.F, 0.F },
  };
  CHECK(sortBackToFront(positions, {}) == std::vector<std::uint32_t>{ 1 });
  CHECK(sortBackToFront(std::vector<Vec3>{ Vec3{ 0.F, 0.F, 1.F } }, {}).empty());
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Sort order follows the camera", "[depth_sort]") {
  const auto positions = std::vector<Vec3>{
    Vec3{ 0.F, 0.F, 1.F },
    Vec3{ 0.F, 0.F, -1.F },
  };
  auto camera = ExaminerCamera{};

  camera.viewAll(ORIGIN, 1.F, Vec3{ 0.F, 1.F, 0.F });  // camera on +Z axis
  CHECK(sortBackToFront(positions, camera.viewMatrix()) == std::vector<std::uint32_t>{ 1, 0 });

  camera.viewAll(ORIGIN, 1.F, Vec3{ 0.F, -1.F, 0.F });  // camera on -Z axis
  CHECK(sortBackToFront(positions, camera.viewMatrix()) == std::vector<std::uint32_t>{ 0, 1 });
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Large scenes sort the same as small ones, with reused memory", "[depth_sort]") {
  // Enough splats to be split across threads. Depths repeat, so buckets hold many splats each.
  auto positions = std::vector<Vec3>(1'000'000);
  for (auto i = 0UZ; i < positions.size(); ++i) {
    positions.at(i) = Vec3{ 0.F, 0.F, -1.F - static_cast<float>(i % 1000) };
  }
  auto sorter = grape::splat::DepthSorter{};
  auto order = std::vector<std::uint32_t>{};
  for (auto pass = 0; pass < 2; ++pass) {
    order = sorter.sort(positions, {}, std::move(order));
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
