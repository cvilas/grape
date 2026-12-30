//=================================================================================================
// Copyright (C) 2024 GRAPE Contributors
//=================================================================================================

// Compile-time tests: a failure breaks the build

#include <cstdint>

#include "grape/utils/enums.h"

// Test-case enumeration with customised range
// NOLINTNEXTLINE(misc-use-internal-linkage)
enum class Color : std::int8_t { Red = -2, Green = 0, Blue = 1, Black = 2, White = 4 };

template <>
struct grape::enums::Range<Color> {
  static constexpr int MIN = -2;
  static constexpr int MAX = 4;
};

namespace {

using grape::enums::cast;
using grape::enums::name;

// Names of valid values
static_assert(name(Color::Red) == "Red");
static_assert(name(Color::Green) == "Green");
static_assert(name(Color::Blue) == "Blue");
static_assert(name(Color::Black) == "Black");
static_assert(name(Color::White) == "White");

// Values outside the range, and invalid values within it, have no name
// NOLINTBEGIN(clang-analyzer-optin.core.EnumCastOutOfRange, cppcoreguidelines-avoid-magic-numbers)
static_assert(name(static_cast<Color>(-3)).empty());
static_assert(name(static_cast<Color>(5)).empty());
static_assert(name(static_cast<Color>(-1)).empty());
static_assert(name(static_cast<Color>(3)).empty());
// NOLINTEND(clang-analyzer-optin.core.EnumCastOutOfRange, cppcoreguidelines-avoid-magic-numbers)

// Names cast back to values
static_assert(cast<Color>("Red") == Color::Red);
static_assert(cast<Color>("Green") == Color::Green);
static_assert(cast<Color>("Blue") == Color::Blue);
static_assert(cast<Color>("Black") == Color::Black);
static_assert(cast<Color>("White") == Color::White);
static_assert(not cast<Color>("Red--").has_value());
static_assert(not cast<Color>("").has_value());

// Enumerations in anonymous namespaces, with the default range
enum class Mode : std::uint8_t { Idle, Active };
static_assert(name(Mode::Active) == "Active");
static_assert(cast<Mode>("Active") == Mode::Active);
static_assert(
    name(static_cast<Mode>(2)).empty());  // NOLINT(clang-analyzer-optin.core.EnumCastOutOfRange)

}  // namespace
