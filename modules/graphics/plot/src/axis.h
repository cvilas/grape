//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

// Plotting logic that is independent of the graphics library

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "grape/plot/style.h"

namespace grape::plot {

//=================================================================================================
/// Range of data values shown along an axis
struct Range {
  double min{ 0. };
  double max{ 1. };

  [[nodiscard]] constexpr auto width() const -> double {
    return max - min;
  }

  [[nodiscard]] constexpr auto contains(double value) const -> bool {
    return value >= min and value <= max;
  }
};

/// @return The range, widened if it is too narrow to resolve in double precision
[[nodiscard]] constexpr auto widened(const Range& range) -> Range {
  constexpr auto MIN_RELATIVE_WIDTH = 1e-12;
  constexpr auto RELATIVE_PAD = 0.05;
  const auto magnitude = std::max(-range.min, range.max);
  if (range.width() > magnitude * MIN_RELATIVE_WIDTH) {
    return range;
  }
  const auto pad = (magnitude > 0.) ? magnitude * RELATIVE_PAD : 1.;
  return { .min = range.min - pad, .max = range.max + pad };
}

//=================================================================================================
/// Linear map from data values to pixels
struct Axis {
  Range range;
  double origin{ 0. };  //!< Pixel position of range.min
  double scale{ 1. };   //!< Pixels per unit of data. Negative if pixels decrease with data

  [[nodiscard]] constexpr auto toPixel(double value) const -> float {
    return static_cast<float>(origin + ((value - range.min) * scale));
  }

  [[nodiscard]] constexpr auto toValue(float pixel) const -> double {
    return range.min + ((static_cast<double>(pixel) - origin) / scale);
  }
};

//-------------------------------------------------------------------------------------------------
/// @return Spacing of about num_steps grid lines over a range: 1, 2, 5 or 10 times a power of 10.
/// Ref: P. S. Heckbert, "Nice Numbers for Graph Labels," Graphics Gems, 1990.
[[nodiscard]] inline auto niceStep(double range_width, int num_steps) -> double {
  // NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)
  const auto rough = range_width / num_steps;
  const auto magnitude = std::pow(10., std::floor(std::log10(rough)));
  const auto ratio = rough / magnitude;
  if (ratio < 1.5) {
    return magnitude;
  }
  if (ratio < 3.5) {
    return 2. * magnitude;
  }
  return ((ratio < 7.5) ? 5. : 10.) * magnitude;
  // NOLINTEND(cppcoreguidelines-avoid-magic-numbers)
}

//-------------------------------------------------------------------------------------------------
/// @return Visually distinct pastel colour for the n-th trace. Hues are spaced by the golden ratio.
/// Reference: docs/how_to_color.md
[[nodiscard]] constexpr auto traceColor(std::size_t index) -> Color {
  // NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)
  constexpr auto GOLDEN_RATIO_CONJUGATE = 0.618033988749895;
  constexpr auto SATURATION = 0.5;
  constexpr auto VALUE = 0.95;
  const auto turns = static_cast<double>(index) * GOLDEN_RATIO_CONJUGATE;
  const auto hue = 6. * (turns - static_cast<double>(static_cast<std::size_t>(turns)));  // [0, 6)
  const auto channel = [hue](double offset) {
    const auto sector = (hue + offset < 6.) ? hue + offset : hue + offset - 6.;
    const auto dip = std::clamp(std::min(sector, 4. - sector), 0., 1.);
    return static_cast<std::uint8_t>(255. * VALUE * (1. - (SATURATION * dip)));
  };
  return { .r = channel(5.), .g = channel(3.), .b = channel(1.), .a = 255 };
  // NOLINTEND(cppcoreguidelines-avoid-magic-numbers)
}

//-------------------------------------------------------------------------------------------------
/// Reduce samples to the lowest and highest in each pixel column, in order of x. Nothing visible is
/// lost, however many samples share a column. One sample beyond either end of the axis is retained,
/// so that lines continue to the edges.
/// @param samples Samples sorted by x
/// @param axis Horizontal axis
/// @param out Memory to reuse for the result
[[nodiscard]] inline auto decimate(std::span<const Sample> samples, const Axis& axis,
                                   std::vector<Sample> out) -> std::vector<Sample> {
  out.clear();
  auto it = std::ranges::lower_bound(samples, axis.range.min, {}, &Sample::x);
  const auto end = std::ranges::upper_bound(it, samples.end(), axis.range.max, {}, &Sample::x);
  if (it != samples.begin()) {
    out.push_back(*std::prev(it));
  }
  auto next_column = 0.;
  while (it != end) {
    // Always advance, since rounding can place a sample at the start of a column in the previous
    // one
    const auto column = std::max(std::floor((it->x - axis.range.min) * axis.scale), next_column);
    next_column = column + 1.;
    const auto column_end = axis.range.min + (next_column / axis.scale);
    auto low = it;
    auto high = it;
    for (++it; it != end and it->x < column_end; ++it) {
      if (it->y < low->y) {
        low = it;
      }
      if (it->y > high->y) {
        high = it;
      }
    }
    const auto first = std::min(low, high);
    const auto second = std::max(low, high);
    out.push_back(*first);
    if (first != second) {
      out.push_back(*second);
    }
  }
  if (end != samples.end()) {
    out.push_back(*end);
  }
  return out;
}

}  // namespace grape::plot
