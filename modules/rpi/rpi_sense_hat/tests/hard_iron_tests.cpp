//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#include <cmath>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "hard_iron.h"

namespace {

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

using namespace grape::rpi::sense_hat;

//-------------------------------------------------------------------------------------------------
TEST_CASE("Hard-iron fit finds the offset from part of the sphere", "[sense_hat]") {
  static constexpr auto FIELD = 49e-6;
  const auto offset = BodyVector{ -40e-6, 5e-6, 10e-6 };
  auto fit = HardIronFit{};
  // No sample points further than 60° above or below the horizontal, or along -y
  for (auto i = -4; i <= 4; ++i) {
    for (auto j = -4; j <= 16; ++j) {
      const auto elevation = 0.25 * i;
      const auto azimuth = 0.25 * j;
      fit.update(offset + FIELD * BodyVector{ std::cos(elevation) * std::cos(azimuth),
                                              std::cos(elevation) * std::sin(azimuth),
                                              std::sin(elevation) });
    }
  }
  REQUIRE(fit.offset().has_value());
  const auto result = fit.offset().value_or(BodyVector{});
  for (auto i = 0UZ; i < 3UZ; ++i) {
    CHECK(result.coordinates()(i) == Catch::Approx(offset.coordinates()(i)).margin(1e-9));
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Hard-iron fit has no result without rotation", "[sense_hat]") {
  auto fit = HardIronFit{};
  CHECK_FALSE(fit.offset().has_value());
  for (auto i = 0; i < 100; ++i) {
    fit.update(BodyVector{ -30e-6, 20e-6, 40e-6 });
  }
  CHECK_FALSE(fit.offset().has_value());
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
