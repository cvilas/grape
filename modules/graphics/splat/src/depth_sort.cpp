//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/splat/depth_sort.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <ranges>
#include <thread>
#include <utility>

namespace grape::splat {

//-------------------------------------------------------------------------------------------------
auto DepthSorter::sort(std::span<const Vec3> positions, const Mat4& view,
                       std::vector<std::uint32_t> storage) -> std::vector<std::uint32_t> {
  auto order = std::move(storage);
  static constexpr auto NUM_BUCKETS = std::size_t{ 1 } << 16U;
  static constexpr auto MIN_SPLATS_PER_THREAD = std::size_t{ 1 } << 16U;

  // NOLINTBEGIN(cppcoreguidelines-pro-bounds-avoid-unchecked-container-access)
  // Unchecked access in hot loops. Indices are bounded by construction.

  // Split the splats into one contiguous range per thread, and run each step on all of them
  const auto count = positions.size();
  const auto max_threads = std::max(1U, std::thread::hardware_concurrency());
  const auto num_threads =
      std::clamp(count / MIN_SPLATS_PER_THREAD, 1UZ, std::size_t{ max_threads });
  const auto chunk = (count + num_threads - 1) / num_threads;
  const auto range = [&](std::size_t thread) {
    return std::pair{ std::min(thread * chunk, count), std::min((thread + 1) * chunk, count) };
  };
  const auto parallel = [num_threads](const auto& step) {
    auto workers = std::vector<std::jthread>{};
    workers.reserve(num_threads - 1);
    for (auto thread = 1UZ; thread < num_threads; ++thread) {
      workers.emplace_back(step, thread);
    }
    step(0UZ);
  };

  // View-space depth (distance along viewing direction) of each splat. Only the third row of the
  // view transform is needed: depth = -(row·p + offset), since the camera looks along -Z.
  const auto row = Vec3{ view.at(2, 0), view.at(2, 1), view.at(2, 2) };
  const auto offset = view.at(2, 3);
  depths_.resize(count);
  auto ranges = std::vector<std::pair<float, float>>(num_threads);  // depth min, max per thread
  parallel([&](std::size_t thread) {
    auto lo = std::numeric_limits<float>::max();
    auto hi = 0.F;
    const auto [first, last] = range(thread);
    for (auto i = first; i < last; ++i) {
      const auto depth = -(dot(row, positions[i]) + offset);
      depths_[i] = depth;
      if (depth > 0.F) {
        lo = std::min(lo, depth);
        hi = std::max(hi, depth);
      }
    }
    ranges[thread] = { lo, hi };
  });
  const auto min_depth = std::ranges::min(ranges | std::views::keys);
  const auto max_depth = std::ranges::max(ranges | std::views::values);
  if (max_depth <= 0.F) {
    order.clear();
    return order;
  }

  // Counting sort on quantised depth, with farthest splats in bucket 0:
  // 1. Each thread counts how many of its splats fall in each bucket
  // 2. Prefix sum over (bucket, thread): where each thread's share of each bucket starts
  // 3. Each thread places its splats at the next free slot of their bucket
  // Threads own consecutive ranges of splats, so the result is the same as a serial sort.
  const auto raw_scale = static_cast<float>(NUM_BUCKETS - 1) / (max_depth - min_depth);
  const auto scale = std::isfinite(raw_scale) ? raw_scale : 0.F;
  const auto bucket_of = [&](float depth) {
    return static_cast<std::size_t>((max_depth - depth) * scale);
  };
  counts_.assign(num_threads * NUM_BUCKETS, 0);
  parallel([&](std::size_t thread) {
    auto* const counts = &counts_[thread * NUM_BUCKETS];
    const auto [first, last] = range(thread);
    for (auto i = first; i < last; ++i) {
      if (depths_[i] > 0.F) {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        ++counts[bucket_of(depths_[i])];
      }
    }
  });
  // Visit counts one histogram at a time: walking across histograms would stride through memory
  starts_.assign(NUM_BUCKETS, 0);
  for (auto thread = 0UZ; thread < num_threads; ++thread) {
    for (auto bucket = 0UZ; bucket < NUM_BUCKETS; ++bucket) {
      starts_[bucket] += counts_[(thread * NUM_BUCKETS) + bucket];
    }
  }
  auto visible = std::uint32_t{ 0 };
  for (auto& start : starts_) {
    visible += std::exchange(start, visible);
  }
  for (auto thread = 0UZ; thread < num_threads; ++thread) {
    for (auto bucket = 0UZ; bucket < NUM_BUCKETS; ++bucket) {
      starts_[bucket] += std::exchange(counts_[(thread * NUM_BUCKETS) + bucket], starts_[bucket]);
    }
  }
  order.resize(visible);
  auto* const out = order.data();
  parallel([&](std::size_t thread) {
    auto* const counts = &counts_[thread * NUM_BUCKETS];
    const auto [first, last] = range(thread);
    for (auto i = first; i < last; ++i) {
      if (depths_[i] > 0.F) {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        out[counts[bucket_of(depths_[i])]++] = static_cast<std::uint32_t>(i);
      }
    }
  });
  return order;
  // NOLINTEND(cppcoreguidelines-pro-bounds-avoid-unchecked-container-access)
}

}  // namespace grape::splat
