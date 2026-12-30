//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <atomic>
#include <cstddef>
#include <limits>
#include <span>
#include <string>
#include <vector>

#include "grape/compiler_attributes.h"
#include "grape/mpscq.h"
#include "grape/plot/style.h"

namespace grape::plot {

//=================================================================================================
/// A single 2D data trace rendered inside a Window. Style can be set from any thread.
class Trace {
public:
  [[nodiscard]] auto name() const GRAPE_LIFETIMEBOUND -> const std::string& {
    return name_;
  }

  void setLineStyle(LineStyle style) {
    line_style_ = style;
  }
  [[nodiscard]] auto lineStyle() const -> LineStyle {
    return line_style_;
  }

  void setPointStyle(PointStyle style) {
    point_style_ = style;
  }
  [[nodiscard]] auto pointStyle() const -> PointStyle {
    return point_style_;
  }

  void setColor(Color color) {
    color_ = color;
  }
  [[nodiscard]] auto color() const -> Color {
    return color_;
  }

  /// Append a data point. Call from one thread only.
  /// @note Silently ignored if x is less than in the previous point, if x or y is not finite, or if
  /// too many points were added since the last frame was rendered.
  void addData(const Sample& sample);

private:
  friend class Window;

  /// @param name The name of the trace
  /// @param color Initial colour
  /// @param max_history Number of most recent samples to retain
  Trace(std::string name, Color color, std::size_t max_history);

  /// @return Retained samples, sorted by x. Valid until the next call. Call from the render thread.
  [[nodiscard]] auto history() -> std::span<const Sample>;

  MPSCQueue incoming_;  // From writer to render thread
  std::string name_;
  std::atomic<Color> color_;
  std::atomic<LineStyle> line_style_{ LineStyle::Line };
  std::atomic<PointStyle> point_style_{ PointStyle::None };
  double last_x_{ std::numeric_limits<double>::lowest() };  // Used by the writer thread only

  // Ring of the most recent samples, used by the render thread only. Each sample is stored twice,
  // half the buffer apart, so that the ring can always be read as one contiguous span. Memory is
  // allocated at construction only.
  std::vector<Sample> ring_;
  std::size_t next_{ 0 };  // Where to write the next sample, in the first half
  std::size_t size_{ 0 };  // Number of samples retained
};

}  // namespace grape::plot
