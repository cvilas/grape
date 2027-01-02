//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include "grape/compiler_attributes.h"

namespace grape::nav_display {

/// Position relative to the centre of the display: x right, y down. See window.h for the scale.
struct Point {
  double x{ 0. };
  double y{ 0. };
};

struct Color {
  std::uint8_t red{ 0U };
  std::uint8_t green{ 0U };
  std::uint8_t blue{ 0U };
  auto operator==(const Color&) const -> bool = default;
};

struct Segment {
  Point from;
  Point to;
  double width{ 0. };
  Color color;
};

struct Triangle {
  std::array<Point, 3U> corners;
  Color color;
};

/// Heights of capital letters and digits
enum class TextSize : std::uint8_t { Small, Medium, Large };
constexpr auto TEXT_HEIGHTS = std::array{ 16., 20., 40. };

//-------------------------------------------------------------------------------------------------
constexpr auto textHeight(TextSize size) -> double {
  return TEXT_HEIGHTS.at(std::to_underlying(size));
}

/// A character of a text
struct Glyph {
  Point centre;   //!< Middle of its cell, half way up a capital letter
  Point forward;  //!< Direction of the text (unit vector)
  TextSize size{ TextSize::Small };
  char character{ ' ' };
  Color color;
};

/// Part of a text that is placed at its anchor. Vertically, it is always the middle.
enum class Align : std::uint8_t { Left, Centre, Right };

//=================================================================================================
/// A drawing made of filled areas, straight lines in front of them, and text in front of both
class Drawing {
public:
  static constexpr auto LINE_WIDTH = 2.;
  static constexpr auto WHITE = Color{ .red = 255U, .green = 255U, .blue = 255U };

  void clear();

  /// Rotates what is drawn from now on about the centre of the display
  /// @param angle Clockwise (rad)
  void setRotation(double angle);

  /// Sets the colour of lines and text, and the width of lines, from now on
  void setPen(Color color, double width = LINE_WIDTH);

  /// Draws a line through points
  void path(std::span<const Point> points);

  /// Draws text in the colour of the pen. Characters that are not printable ASCII show as '?'.
  void text(Point anchor, std::string_view string, Align align, TextSize size = TextSize::Small);

  /// Fills a convex polygon. Its edges are not smoothed: cover those that are not level or upright
  /// with a line.
  void fill(std::span<const Point> corners, Color color);

  /// In drawing order
  [[nodiscard]] auto triangles() const GRAPE_LIFETIMEBOUND -> std::span<const Triangle> {
    return triangles_;
  }

  /// In drawing order, in front of all triangles
  [[nodiscard]] auto segments() const GRAPE_LIFETIMEBOUND -> std::span<const Segment> {
    return segments_;
  }

  /// In front of all triangles and segments
  [[nodiscard]] auto glyphs() const GRAPE_LIFETIMEBOUND -> std::span<const Glyph> {
    return glyphs_;
  }

private:
  [[nodiscard]] auto rotated(Point point) const -> Point;

  double cos_{ 1. };
  double sin_{ 0. };
  Color pen_color_{ WHITE };
  double pen_width_{ LINE_WIDTH };
  // These keep their memory from frame to frame
  std::vector<Triangle> triangles_;
  std::vector<Segment> segments_;
  std::vector<Glyph> glyphs_;
};

}  // namespace grape::nav_display
