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
TEST_CASE("Path joins its points", "[nav_display]") {
  auto drawing = Drawing{};
  drawing.path({ { { 0., 0. }, { 1., 0. }, { 1., 2. } } });
  REQUIRE(drawing.segments().size() == 2UZ);
  CHECK(drawing.segments().back().from.x == Catch::Approx(1.));
  CHECK(drawing.segments().back().to.y == Catch::Approx(2.));
  drawing.clear();
  CHECK(drawing.segments().empty());
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Rotation is clockwise on the display", "[nav_display]") {
  auto drawing = Drawing{};
  drawing.setRotation(std::numbers::pi / 2.);
  drawing.path({ { { 0., 0. }, { 1., 0. } } });  // points right, then down
  CHECK(drawing.segments().front().to.x == Catch::Approx(0.).margin(1e-9));
  CHECK(drawing.segments().front().to.y == Catch::Approx(1.));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Fill covers a polygon", "[nav_display]") {
  auto drawing = Drawing{};
  drawing.fill({ { { 0., 0. }, { 2., 0. }, { 2., 3. }, { 0., 3. } } }, Drawing::WHITE);
  auto area = 0.;
  for (const auto& [corners, color] : drawing.triangles()) {
    const auto& [p0, p1, p2] = corners;
    area += std::abs(((p1.x - p0.x) * (p2.y - p0.y)) - ((p1.y - p0.y) * (p2.x - p0.x))) / 2.;
    CHECK(color == Drawing::WHITE);
  }
  CHECK(area == Catch::Approx(6.));
  drawing.clear();
  CHECK(drawing.triangles().empty());
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Text is placed by its anchor", "[nav_display]") {
  static constexpr auto TEXT = std::string_view{ "0123" };
  static constexpr auto ANCHOR = Point{ .x = 100., .y = 50. };
  // Ends of the text, half a character beyond the centres of the first and the last
  const auto ends = [](Align align, TextSize size) -> std::pair<double, double> {
    auto drawing = Drawing{};
    drawing.text(ANCHOR, TEXT, align, size);
    const auto glyphs = drawing.glyphs();
    REQUIRE(glyphs.size() == TEXT.size());
    for (auto i = 0UZ; i < TEXT.size(); ++i) {
      CHECK(glyphs.at(i).character == TEXT.at(i));
      CHECK(glyphs.at(i).size == size);
      CHECK(glyphs.at(i).centre.y == Catch::Approx(ANCHOR.y));
    }
    const auto half_advance = (glyphs.at(1).centre.x - glyphs.at(0).centre.x) / 2.;
    return { glyphs.front().centre.x - half_advance, glyphs.back().centre.x + half_advance };
  };
  for (const auto size : { TextSize::Small, TextSize::Medium, TextSize::Large }) {
    CHECK(ends(Align::Left, size).first == Catch::Approx(ANCHOR.x));
    CHECK(ends(Align::Right, size).second == Catch::Approx(ANCHOR.x));
    const auto [left, right] = ends(Align::Centre, size);
    CHECK(left < right);
    CHECK((left + right) / 2. == Catch::Approx(ANCHOR.x));
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Text rotates with the drawing", "[nav_display]") {
  auto drawing = Drawing{};
  drawing.setRotation(std::numbers::pi / 2.);
  drawing.text({ 10., 0. }, "0", Align::Centre);  // right of the centre, then below it
  const auto& glyph = drawing.glyphs().front();
  CHECK(glyph.centre.x == Catch::Approx(0.).margin(1e-9));
  CHECK(glyph.centre.y == Catch::Approx(10.));
  CHECK(glyph.forward.x == Catch::Approx(0.).margin(1e-9));
  CHECK(glyph.forward.y == Catch::Approx(1.));
  drawing.clear();
  CHECK(drawing.glyphs().empty());
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,modernize-use-designated-initializers)

}  // namespace
