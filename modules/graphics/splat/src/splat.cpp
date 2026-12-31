//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/splat/splat.h"

#include <algorithm>
#include <cstddef>
#include <vector>

namespace grape::splat {

//-------------------------------------------------------------------------------------------------
auto computeBounds(std::span<const Vec3> positions) -> Sphere {
  if (positions.empty()) {
    return {};
  }
  auto values = std::vector<float>(positions.size());
  const auto median_of = [&](const auto& measure) {
    std::ranges::transform(positions, values.begin(), measure);
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::ranges::nth_element(values, middle);
    return *middle;
  };
  const auto center = Vec3{
    median_of([](const Vec3& pos) { return pos(0); }),
    median_of([](const Vec3& pos) { return pos(1); }),
    median_of([](const Vec3& pos) { return pos(2); }),
  };
  const auto radius = median_of([&](const Vec3& pos) { return linalg::norm(pos - center); });
  return { .center = center, .radius = radius };
}

}  // namespace grape::splat
