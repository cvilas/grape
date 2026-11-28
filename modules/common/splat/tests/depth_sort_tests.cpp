//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <cstdint>
#include <vector>

#include "catch2/catch_test_macros.hpp"
#include "grape/splat/depth_sort.h"
#include "grape/splat/examiner_camera.h"

namespace {

using grape::splat::ExaminerCamera;
using grape::splat::ORIGIN;
using grape::splat::sortBackToFront;
using grape::splat::Vec3;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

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

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
