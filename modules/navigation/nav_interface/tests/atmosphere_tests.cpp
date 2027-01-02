//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#include "catch2/catch_approx.hpp"
#include "catch2/catch_test_macros.hpp"
#include "grape/nav_interface/atmosphere.h"

namespace {

using Catch::Approx;
namespace nav_interface = grape::nav_interface;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

//-------------------------------------------------------------------------------------------------
TEST_CASE("ISA pressure altitude", "[nav_interface][atmosphere]") {
  CHECK(nav_interface::pressureAltitude(101325.) == Approx(0.).margin(1e-9));
  // ISA: 1000 m at 89874.6 Pa
  CHECK(nav_interface::pressureAltitude(89874.6) == Approx(1000.).margin(0.5));
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
