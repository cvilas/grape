//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/splat/depth_sort.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <limits>
#include <ranges>
#include <thread>
#include <utility>

namespace grape::splat {

//-------------------------------------------------------------------------------------------------
auto DepthSorter::sort(std::span<const Vec3> positions, const Mat4& view)
    -> std::span<const std::uint32_t> {
  static constexpr auto NUM_BUCKETS = std::size_t{ 1 } << 16U;
  static constexpr auto MIN_SPLATS_PER_CHUNK = std::size_t{ 1 } << 16U;
  static constexpr auto MAX_CHUNKS = 16UZ;
  static constexpr auto MAX_THREADS = 3UZ;  // Leaves cores free for other work, at little cost

  // NOLINTBEGIN(cppcoreguidelines-pro-bounds-avoid-unchecked-container-access)
  // Unchecked access in hot loops. Indices are bounded by construction.

  // Split the splats into contiguous chunks. In each step, a thread takes another chunk whenever it
  // is free, so that one on a slow or busy core does not hold up the others.
  const auto count = positions.size();
  const auto num_chunks = std::clamp(count / MIN_SPLATS_PER_CHUNK, 1UZ, MAX_CHUNKS);
  const auto chunk_size = (count + num_chunks - 1) / num_chunks;
  const auto range = [&](std::size_t chunk) {
    return std::pair{ std::min(chunk * chunk_size, count),
                      std::min((chunk + 1) * chunk_size, count) };
  };
  const auto parallel = [num_chunks](const auto& step) {
    auto next = std::atomic_size_t{ 0 };
    const auto work = [&next, &step, num_chunks] {
      for (auto chunk = next++; chunk < num_chunks; chunk = next++) {
        step(chunk);
      }
    };
    auto workers = std::array<std::jthread, MAX_THREADS - 1>{};
    for (auto& worker : workers | std::views::take(num_chunks - 1)) {
      worker = std::jthread(work);
    }
    work();
  };

  // View-space depth (distance along viewing direction) of each splat. Only the third row of the
  // view transform is needed: depth = -(row·p + offset), since the camera looks along -Z.
  const auto row = Vec3{ view.at(2, 0), view.at(2, 1), view.at(2, 2) };
  const auto offset = view.at(2, 3);
  depths_.resize(count);
  static constexpr auto EMPTY = std::pair{ std::numeric_limits<float>::max(), 0.F };
  auto ranges = std::array<std::pair<float, float>, MAX_CHUNKS>{};  // depth min, max per chunk
  ranges.fill(EMPTY);
  parallel([&](std::size_t chunk) {
    auto [lo, hi] = EMPTY;
    const auto [first, last] = range(chunk);
    for (auto i = first; i < last; ++i) {
      const auto raw_depth = -(dot(row, positions[i]) + offset);
      const auto depth = (raw_depth <= std::numeric_limits<float>::max()) ? raw_depth : 0.F;
      depths_[i] = depth;
      if (depth > 0.F) {
        lo = std::min(lo, depth);
        hi = std::max(hi, depth);
      }
    }
    ranges.at(chunk) = { lo, hi };
  });
  const auto min_depth = std::ranges::min(ranges | std::views::keys);
  const auto max_depth = std::ranges::max(ranges | std::views::values);
  if (max_depth <= 0.F) {
    return {};
  }

  // Counting sort on quantised depth, with farthest splats in bucket 0:
  // 1. Count how many splats of each chunk fall in each bucket
  // 2. Prefix sum over (bucket, chunk): where each chunk's share of each bucket starts
  // 3. Place the splats of each chunk at the next free slot of their bucket
  // Chunks are in order, so the result is the same as a serial sort.
  const auto raw_scale = static_cast<float>(NUM_BUCKETS - 1) / (max_depth - min_depth);
  const auto scale = std::isfinite(raw_scale) ? raw_scale : 0.F;
  const auto bucket_of = [&](float depth) {
    return static_cast<std::size_t>((max_depth - depth) * scale);
  };
  counts_.assign(num_chunks * NUM_BUCKETS, 0);
  parallel([&](std::size_t chunk) {
    auto* const counts = &counts_[chunk * NUM_BUCKETS];
    const auto [first, last] = range(chunk);
    for (auto i = first; i < last; ++i) {
      if (depths_[i] > 0.F) {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        ++counts[bucket_of(depths_[i])];
      }
    }
  });
  // Visit counts one histogram at a time: walking across histograms would stride through memory
  starts_.assign(NUM_BUCKETS, 0);
  for (auto chunk = 0UZ; chunk < num_chunks; ++chunk) {
    for (auto bucket = 0UZ; bucket < NUM_BUCKETS; ++bucket) {
      starts_[bucket] += counts_[(chunk * NUM_BUCKETS) + bucket];
    }
  }
  auto visible = std::uint32_t{ 0 };
  for (auto& start : starts_) {
    visible += std::exchange(start, visible);
  }
  for (auto chunk = 0UZ; chunk < num_chunks; ++chunk) {
    for (auto bucket = 0UZ; bucket < NUM_BUCKETS; ++bucket) {
      starts_[bucket] += std::exchange(counts_[(chunk * NUM_BUCKETS) + bucket], starts_[bucket]);
    }
  }
  order_.resize(visible);
  auto* const out = order_.data();
  parallel([&](std::size_t chunk) {
    auto* const counts = &counts_[chunk * NUM_BUCKETS];
    const auto [first, last] = range(chunk);
    for (auto i = first; i < last; ++i) {
      if (depths_[i] > 0.F) {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
        out[counts[bucket_of(depths_[i])]++] = static_cast<std::uint32_t>(i);
      }
    }
  });
  return order_;
  // NOLINTEND(cppcoreguidelines-pro-bounds-avoid-unchecked-container-access)
}

}  // namespace grape::splat
