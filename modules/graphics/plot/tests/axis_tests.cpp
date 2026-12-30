//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <algorithm>
#include <cstddef>
#include <vector>

#include "axis.h"
#include "catch2/catch_approx.hpp"
#include "catch2/catch_test_macros.hpp"

namespace {

using Catch::Approx;
using grape::plot::Axis;
using grape::plot::Sample;
using grape::plot::widened;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

//-------------------------------------------------------------------------------------------------
TEST_CASE("Only ranges too narrow to resolve are widened", "[axis]") {
  CHECK(widened({ .min = 0., .max = 1e-9 }).width() == Approx(1e-9));
  CHECK(widened({ .min = 0., .max = 0. }).width() == Approx(2.));
  for (const auto value : { 5., -5., 1e-9, 1e15 }) {
    const auto range = widened({ .min = value, .max = value });
    CHECK(range.min < value);
    CHECK(range.max > value);
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Axis maps values to pixels and back", "[axis]") {
  constexpr auto AXIS = Axis{ .range = { .min = 10., .max = 20. }, .origin = 300., .scale = -20. };
  CHECK(AXIS.toPixel(10.) == Approx(300.F));
  CHECK(AXIS.toPixel(20.) == Approx(100.F));
  CHECK(AXIS.toValue(200.F) == Approx(15.));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Grid steps are 1, 2 or 5 times a power of 10", "[axis]") {
  CHECK(grape::plot::niceStep(5., 5) == Approx(1.));
  CHECK(grape::plot::niceStep(0.1, 5) == Approx(0.02));
  CHECK(grape::plot::niceStep(2400., 5) == Approx(500.));
  CHECK(grape::plot::niceStep(45., 5) == Approx(10.));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Decimation keeps the extremes in each pixel column", "[axis]") {
  // 100 samples in each of 10 columns, with a peak and a trough in each
  auto samples = std::vector<Sample>{};
  for (auto i = 0; i < 1000; ++i) {
    samples.push_back({ .x = static_cast<double>(i), .y = 0. });
  }
  for (auto i = 0UZ; i < 1000; i += 100) {
    samples.at(i + 30).y = 1.;
    samples.at(i + 60).y = -1.;
  }
  const auto out =
      decimate(samples, { .range = { .min = 0., .max = 1000. }, .origin = 0., .scale = 0.01 }, {});
  REQUIRE(out.size() == 20);
  for (auto i = 0UZ; i < 10; ++i) {
    const auto start = static_cast<double>(100 * i);
    CHECK(out.at(2 * i).x == Approx(start + 30.));
    CHECK(out.at(2 * i).y == Approx(1.));
    CHECK(out.at((2 * i) + 1).x == Approx(start + 60.));
    CHECK(out.at((2 * i) + 1).y == Approx(-1.));
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Decimation keeps sparse samples, and one beyond each end of the axis", "[axis]") {
  auto samples = std::vector<Sample>{};
  for (auto i = 0; i < 10; ++i) {
    samples.push_back({ .x = static_cast<double>(i), .y = 0. });
  }
  const auto out =
      decimate(samples, { .range = { .min = 2.5, .max = 5.5 }, .origin = 0., .scale = 100. }, {});
  REQUIRE(out.size() == 5);
  CHECK(out.front().x == Approx(2.));
  CHECK(out.back().x == Approx(6.));

  CHECK(decimate({}, Axis{}, {}).empty());
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Trace colours are distinct", "[axis]") {
  STATIC_REQUIRE(grape::plot::traceColor(0) == grape::plot::Color{ 242, 121, 121, 255 });
  STATIC_REQUIRE(grape::plot::traceColor(1) != grape::plot::traceColor(2));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Decimation keeps at most two samples per column", "[axis]") {
  // Samples on the boundaries between columns are subject to rounding
  static constexpr auto NUM_COLUMNS = 1000UZ;
  auto samples = std::vector<Sample>{ {} };
  auto most = 0UZ;
  for (auto i = 1; i <= 4000; ++i) {
    samples.push_back({ .x = i * 1e-3, .y = static_cast<double>(i % 3) });
    const auto width = samples.back().x;
    const auto axis =
        Axis{ .range = { .min = 0., .max = width }, .origin = 0., .scale = NUM_COLUMNS / width };
    most = std::max(most, decimate(samples, axis, {}).size());
  }
  CHECK(most <= 2 * (NUM_COLUMNS + 2));
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
