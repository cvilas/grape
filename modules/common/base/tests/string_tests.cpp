//=================================================================================================
// Copyright (C) 2024 GRAPE Contributors
//=================================================================================================

#include <array>
#include <string_view>

#include "catch2/catch_test_macros.hpp"
#include "grape/fixed_string.h"

namespace {

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

using FixedString8 = grape::FixedString<8>;
using namespace std::string_view_literals;

// Everything except format-string construction is verified at compile time

// Default construction
static_assert(FixedString8{}.empty());
static_assert(FixedString8{}.length() == 0);  // NOLINT(readability-container-size-empty)
static_assert(FixedString8{}.maxSize() == 7);

// Construction from pointer, literal (truncating) and buffer
static_assert([] {
  constexpr const char* STR = "1234";
  constexpr FixedString8 STR8(STR);
  return STR8.length() == 4 and not STR8.empty() and STR8.maxSize() == 7;
}());
static_assert(FixedString8{ "abcdefghij" }.str() == "abcdefg"sv);
static_assert(FixedString8{ "lmnopqrstuvxyz" }.str() == "lmnopqr"sv);
static_assert([] {
  constexpr auto BUFFER =
      std::array<char, 24>{ 'H', 'e', 'l', 'l', 'o', ' ', 'W', 'o', 'r', 'l', 'd', '!', '\0' };
  constexpr grape::FixedString<24> STR(BUFFER.data());
  return STR.str() == "Hello World!"sv and STR.length() == 12 and STR.maxSize() == 23;
}());

// Copy assignment
static_assert([] {
  constexpr FixedString8 STR1{ "1234" };
  FixedString8 str2{ "lmnopqr" };
  str2 = STR1;
  return str2 == STR1 and str2.str() == "1234"sv;
}());

// string_view interop
static_assert(FixedString8{ "abcdefghij" }.str().substr(0, 2) == "ab"sv);

// Comparison
static_assert(FixedString8{ "abcd" } == FixedString8{ "abcd" });
static_assert(FixedString8{ "abcd" } != FixedString8{ "abcf" });

// Append truncates at capacity
static_assert([] {
  FixedString8 str{ "abc" };
  str.append("d");
  const auto after_one = str.str() == "abcd"sv;
  str.append("efghi", 5);
  return after_one and str.str() == "abcdefg"sv;
}());

// Clear
static_assert([] {
  FixedString8 str{ "abcdefg" };
  str.clear();
  return str.empty() and str.str().empty();
}());

// Swap
static_assert([] {
  FixedString8 str1{ "xyz" };
  FixedString8 str2{ "34" };
  str2.swap(str1);
  return str2.str() == "xyz"sv and str1.str() == "34"sv;
}());

// Footprint
static_assert(sizeof(FixedString8) == 8);

//-------------------------------------------------------------------------------------------------
TEST_CASE("Construct with format string", "[FixedString]") {
  SECTION("Format string fits within capacity") {
    const grape::FixedString<16> str("{} + {} = {}", 2, 3, 5);
    REQUIRE(std::string_view(str.data()) == "2 + 3 = 5");
    REQUIRE(str.length() == 9);
  }

  SECTION("Format string exceeds capacity") {
    const grape::FixedString<10> str("Long string: {}", "too long");
    REQUIRE(std::string_view(str.data()) == "Long stri");
    REQUIRE(str.length() == 9);
  }

  SECTION("Empty format string") {
    const grape::FixedString<8> str("", 42);
    REQUIRE(str.empty());
  }

  SECTION("Format string with multiple types") {
    const grape::FixedString<32> str("{} {} {:.2f}", "Answer:", 42, 1.23456);
    REQUIRE(std::string_view(str.data()) == "Answer: 42 1.23");
    REQUIRE(str.length() == 15);
  }
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
