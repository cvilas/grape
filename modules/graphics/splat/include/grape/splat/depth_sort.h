//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "grape/compiler_attributes.h"
#include "grape/splat/math.h"

namespace grape::splat {

//=================================================================================================
/// Orders splats for back-to-front alpha blending.
///
/// Why sort? Splats are semi-transparent. Blending a splat over the image computes
/// `new = splat·α + (1 - α)·old`, which is only correct if everything behind the splat is already
/// in `old`. So splats must be drawn farthest first. Sorting once per splat (by centre depth)
/// rather than per pixel is the key approximation that makes gaussian splatting fast. It is
/// occasionally wrong where splats intersect, which shows up as brief 'popping' as the view moves.
///
/// How: The depth range is divided into 65536 buckets and splats are distributed into them with a
/// counting sort. This is O(N), much faster than a comparison sort for millions of splats, and the
/// rounding error (range/65536) is too small to matter. Splats behind the camera, or
/// not at a finite depth, are dropped. Large scenes are split into chunks, shared by a few threads.
/// A million splats take a few milliseconds, much less than drawing them.
class DepthSorter {
public:
  /// @param positions Splat centres
  /// @param view World-to-camera transform (camera looks along its -Z axis)
  /// @return Indices into `positions`, farthest first. Valid until the next call.
  [[nodiscard]] auto sort(std::span<const Vec3> positions, const Mat4& view) GRAPE_LIFETIMEBOUND
      -> std::span<const std::uint32_t>;

private:
  // Kept between calls, so that repeated sorts do not reallocate memory
  std::vector<float> depths_;
  std::vector<std::uint32_t> counts_;  // Bucket counts, one histogram per chunk of splats
  std::vector<std::uint32_t> starts_;  // Where each bucket starts in the output
  std::vector<std::uint32_t> order_;
};

}  // namespace grape::splat
