//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#include "drawing.h"

#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>

#include "grape/font/roboto_mono.h"

namespace grape::nav_display {

//-------------------------------------------------------------------------------------------------
void Drawing::clear() {
  triangles_.clear();
  segments_.clear();
  glyphs_.clear();
  setRotation(0.);
  setPen(WHITE);
}

//-------------------------------------------------------------------------------------------------
void Drawing::setRotation(double angle) {
  cos_ = std::cos(angle);
  sin_ = std::sin(angle);
}

//-------------------------------------------------------------------------------------------------
auto Drawing::rotated(Point point) const -> Point {
  return { .x = (cos_ * point.x) - (sin_ * point.y), .y = (sin_ * point.x) + (cos_ * point.y) };
}

//-------------------------------------------------------------------------------------------------
void Drawing::setPen(Color color, double width) {
  pen_color_ = color;
  pen_width_ = width;
}

//-------------------------------------------------------------------------------------------------
void Drawing::path(std::span<const Point> points) {
  auto previous = std::optional<Point>{};
  for (const auto& point : points) {
    const auto current = rotated(point);
    if (previous) {
      segments_.push_back(
          { .from = *previous, .to = current, .width = pen_width_, .color = pen_color_ });
    }
    previous = current;
  }
}

//-------------------------------------------------------------------------------------------------
void Drawing::fill(std::span<const Point> corners, Color color) {
  for (auto i = 2UZ; i < corners.size(); ++i) {
    triangles_.push_back({
        .corners = {
            rotated(corners.front()),
            rotated(corners.at(i - 1UZ)),
            rotated(corners.at(i)),
        },
        .color = color,
    });
  }
}

//-------------------------------------------------------------------------------------------------
void Drawing::text(Point anchor, std::string_view string, Align align, TextSize size) {
  static constexpr auto HALF = 0.5;
  static constexpr auto ADVANCE = font::ROBOTO_MONO_ADVANCE / font::ROBOTO_MONO_CAPITAL_HEIGHT;
  const auto advance = ADVANCE * textHeight(size);
  const auto width = static_cast<double>(string.size()) * advance;
  auto centre = Point{ .x = anchor.x + (HALF * advance), .y = anchor.y };
  if (align == Align::Centre) {
    centre.x -= HALF * width;
  } else if (align == Align::Right) {
    centre.x -= width;
  }
  for (const auto character : string) {
    glyphs_.push_back({
        .centre = rotated(centre),
        .forward = { .x = cos_, .y = sin_ },
        .size = size,
        .character = character,
        .color = pen_color_,
    });
    centre.x += advance;
  }
}

}  // namespace grape::nav_display
