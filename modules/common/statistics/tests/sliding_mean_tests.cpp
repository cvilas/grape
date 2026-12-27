//=================================================================================================
// Copyright (C) 2025 GRAPE Contributors
//=================================================================================================

#include <tuple>

#include "catch2/catch_approx.hpp"
#include "catch2/catch_test_macros.hpp"
#include "grape/statistics/sliding_mean.h"

namespace {

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

using grape::statistics::SlidingMean;

constexpr auto near(double actual, double expected, double tolerance = 1e-6) -> bool {
  return (actual - expected) <= tolerance and (expected - actual) <= tolerance;
}

// Functional behaviour is verified at compile time: a failure breaks the build

// A single value has its own mean and zero variance
static_assert([] {
  for (const auto value : { 42.0, 0.0, -10.5 }) {
    auto sliding_mean = SlidingMean<double, 5>{};
    const auto stats = sliding_mean.append(value);
    if (not near(stats.mean, value) or not near(stats.variance, 0.0)) {
      return false;
    }
  }
  auto sliding_mean = SlidingMean<double, 5>{};
  std::ignore = sliding_mean.append(5.0);
  const auto stats = sliding_mean.append(5.0);
  return near(stats.mean, 5.0) and near(stats.variance, 0.0);
}());

// The window slides once full
static_assert([] {
  auto sliding_mean = SlidingMean<double, 3>{};
  struct Expected {
    double input;
    double mean;
    double variance;
  };
  for (const auto& step : {
           Expected{ .input = 1.0, .mean = 1.0, .variance = 0.0 },
           Expected{ .input = 2.0, .mean = 1.5, .variance = 0.5 },
           Expected{ .input = 5.0, .mean = 8.0 / 3.0, .variance = 13.0 / 3.0 },
           Expected{ .input = 8.0, .mean = 5.0, .variance = 9.0 },
           Expected{ .input = 9.0, .mean = 22.0 / 3.0, .variance = 13.0 / 3.0 },
       }) {
    const auto stats = sliding_mean.append(step.input);
    if (not near(stats.mean, step.mean) or not near(stats.variance, step.variance)) {
      return false;
    }
  }
  return true;
}());

// Reset discards history whether the window is partially filled, full or has slid
static_assert([] {
  for (const auto num_prior : { 2, 3, 5 }) {
    auto sliding_mean = SlidingMean<double, 3>{};
    for (auto i = 1; i <= num_prior; ++i) {
      std::ignore = sliding_mean.append(static_cast<double>(i));
    }
    const auto stats = sliding_mean.append(99.0, true);
    if (not near(stats.mean, 99.0) or not near(stats.variance, 0.0)) {
      return false;
    }
  }
  return true;
}());

//-------------------------------------------------------------------------------------------------
TEST_CASE("SlidingMean: Tests numerical stability and edge cases", "[statistics][sliding_mean]") {
  auto sliding_mean = grape::statistics::SlidingMean<double, 3>{};

  SECTION("Very small values") {
    std::ignore = sliding_mean.append(1e-100);
    const auto stats = sliding_mean.append(2e-100);
    REQUIRE(stats.mean == Catch::Approx(1.5e-100));
    REQUIRE(stats.variance >= 0.0);  // Variance should be non-negative
  }

  SECTION("Very large values") {
    std::ignore = sliding_mean.append(1e100);
    const auto stats = sliding_mean.append(2e100);
    REQUIRE(stats.mean == Catch::Approx(1.5e100));
    REQUIRE(stats.variance >= 0.0);
  }

  SECTION("Mixed scale values") {
    std::ignore = sliding_mean.append(1e-6);
    std::ignore = sliding_mean.append(1.0);
    const auto stats = sliding_mean.append(1e6);
    const auto expected_mean = (1e-6 + 1.0 + 1e6) / 3.0;
    REQUIRE(stats.mean == Catch::Approx(expected_mean));
    REQUIRE(stats.variance >= 0.0);
  }

  SECTION("Welford's algorithm stability test") {
    const auto base = 1e12;
    std::ignore = sliding_mean.append(base + 1.0);
    std::ignore = sliding_mean.append(base + 2.0);
    const auto stats = sliding_mean.append(base + 3.0);
    REQUIRE(stats.mean == Catch::Approx(base + 2.0));
    REQUIRE(stats.variance == Catch::Approx(1.0));  // ((1-2)² + (2-2)² + (3-2)²) / 2 = 1
  }
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
