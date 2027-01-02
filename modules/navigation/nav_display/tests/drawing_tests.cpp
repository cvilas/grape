//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#include <cmath>
#include <numbers>
#include <string_view>
#include <utility>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "drawing.h"

namespace {

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,modernize-use-designated-initializers)

using namespace grape::nav_display;

//-------------------------------------------------------------------------------------------------
TEST_CASE("Lines join points, and turn clockwise with the drawing", "[nav_display]") {
  auto drawing = Drawing{};
  drawing.setRotation(std::numbers::pi / 2.);
  drawing.path({ { { 0., 0. }, { 1., 0. }, { 1., 2. } } });
  REQUIRE(drawing.segments().size() == 2UZ);
  const auto& last = drawing.segments().back();
  CHECK(last.from.x == Catch::Approx(0.).margin(1e-9));
  CHECK(last.from.y == Catch::Approx(1.));
  CHECK(last.to.x == Catch::Approx(-2.));
  CHECK(last.to.y == Catch::Approx(1.));
  drawing.clear();
  CHECK(drawing.segments().empty());
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Fill covers a polygon", "[nav_display]") {
  auto drawing = Drawing{};
  drawing.fill({ { { 0., 0. }, { 4., 0. }, { 2., 3. }, { 0., 3. } } }, Drawing::WHITE);
  auto area = 0.;
  for (const auto& [corners, color] : drawing.triangles()) {
    const auto& [p0, p1, p2] = corners;
    area += std::abs(((p1.x - p0.x) * (p2.y - p0.y)) - ((p1.y - p0.y) * (p2.x - p0.x))) / 2.;
    CHECK(color == Drawing::WHITE);
  }
  CHECK(area == Catch::Approx(9.));
  drawing.clear();
  CHECK(drawing.triangles().empty());
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Text is placed by its anchor, and turns with the drawing", "[nav_display]") {
  static constexpr auto TEXT = std::string_view{ "0123" };
  static constexpr auto ANCHOR = Point{ .x = 100., .y = 50. };
  auto drawing = Drawing{};
  // Ends of the text, half a character beyond the centres of the first and the last
  const auto ends = [&drawing](Align align) -> std::pair<double, double> {
    drawing.clear();
    drawing.setRotation(std::numbers::pi / 2.);  // text runs down, left of the centre
    drawing.text(ANCHOR, TEXT, align, TextSize::Large);
    const auto glyphs = drawing.glyphs();
    REQUIRE(glyphs.size() == TEXT.size());
    for (auto i = 0UZ; i < TEXT.size(); ++i) {
      CHECK(glyphs.at(i).character == TEXT.at(i));
      CHECK(glyphs.at(i).size == TextSize::Large);
      CHECK(glyphs.at(i).centre.x == Catch::Approx(-ANCHOR.y));
      CHECK(glyphs.at(i).forward.y == Catch::Approx(1.));
    }
    const auto half_advance = (glyphs.at(1).centre.y - glyphs.at(0).centre.y) / 2.;
    CHECK(half_advance > 0.);
    return { glyphs.front().centre.y - half_advance, glyphs.back().centre.y + half_advance };
  };
  CHECK(ends(Align::Left).first == Catch::Approx(ANCHOR.x));
  CHECK(ends(Align::Right).second == Catch::Approx(ANCHOR.x));
  const auto [start, end] = ends(Align::Centre);
  CHECK((start + end) / 2. == Catch::Approx(ANCHOR.x));
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,modernize-use-designated-initializers)

}  // namespace
