//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

#include <algorithm>
#include <bit>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "catch2/catch_test_macros.hpp"
#include "grape/conio/program_options.h"

// Defined at file scope so it works with Clang
enum class Speed : std::uint8_t { Slow, Medium, Fast };  // NOLINT(misc-use-internal-linkage)

namespace {

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

using grape::conio::ProgramDescription;
using grape::conio::ProgramOptions;

//-------------------------------------------------------------------------------------------------
// Parses args as given on the command line, after the program name
auto parse(ProgramDescription&& desc, std::vector<const char*> args = {}) -> ProgramOptions {
  args.insert(args.begin(), "program_name");
  return std::move(desc).parse(static_cast<int>(args.size()), args.data());
}

//-------------------------------------------------------------------------------------------------
template <grape::conio::OptionValue T>
auto roundTrip(const T& default_value) -> T {
  return parse(ProgramDescription("round trip").declareOption<T>("key", "a key", default_value))
      .template get<T>("key");
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("'help' cannot be declared as an option key", "[program_options]") {
  REQUIRE_THROWS(ProgramDescription("reserved key test").declareOption<int>("help", "a key", 0));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Duplicate option declarations are not allowed", "[program_options]") {
  static constexpr auto KEY = "duplicated_key";
  REQUIRE_THROWS(ProgramDescription("duplicate option declarations test")
                     .declareOption<int>(KEY, "a key", 1)
                     .declareOption<std::string>(KEY, "duplicate", ""));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Querying undeclared options is not allowed", "[program_options]") {
  const auto args = parse(ProgramDescription("undeclared option test"));
  REQUIRE_THROWS(args.get<std::string>("undeclared_key"));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Undeclared options on the command line are not allowed", "[program_options]") {
  REQUIRE_THROWS(parse(ProgramDescription("typo test").declareOption<int>("port", "a port", 80),
                       { "--prot=99" }));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Arguments that are not options are not allowed", "[program_options]") {
  REQUIRE_THROWS(parse(ProgramDescription("positional argument test"), { "value" }));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Required option must be specified on the command line", "[program_options]") {
  REQUIRE_THROWS(
      parse(ProgramDescription("missing option test").declareOption<std::string>("key", "a key")));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Type mismatch between declaration and parsing is not allowed", "[program_options]") {
  const auto args =
      parse(ProgramDescription("type mismatch test").declareOption<int>("key", "a key", 1));
  REQUIRE_THROWS(args.get<std::string>("key"));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Unparsable value specified at runtime is not allowed", "[program_options]") {
  const auto args =
      parse(ProgramDescription("unparsable option test").declareOption<int>("key", ""),
            { "--key=\"a string value\"" });
  REQUIRE_THROWS(args.get<int>("key"));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Numbers with trailing characters are not allowed", "[program_options]") {
  const auto args =
      parse(ProgramDescription("trailing test").declareOption<int>("key", ""), { "--key=12ab" });
  REQUIRE_THROWS(args.get<int>("key"));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Negative values for unsigned options are not allowed", "[program_options]") {
  const auto args =
      parse(ProgramDescription("unsigned test").declareOption<unsigned>("key", ""), { "--key=-1" });
  REQUIRE_THROWS(args.get<unsigned>("key"));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Reads required option if specified on the command line", "[program_options]") {
  const auto args =
      parse(ProgramDescription("required option test").declareOption<int>("key", "a key"),
            { "--key=16" });
  REQUIRE(args.get<int>("key") == 16);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Default value is overridden when optional argument is specified", "[program_options]") {
  const auto args = parse(
      ProgramDescription("override test").declareOption<int>("key", "a key", 20), { "--key=10" });
  REQUIRE(args.get<int>("key") == 10);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Default values are read back unchanged", "[program_options]") {
  REQUIRE(roundTrip(true) == true);
  REQUIRE(roundTrip(false) == false);
  REQUIRE(roundTrip(-42) == -42);
  REQUIRE(roundTrip(42U) == 42U);
  // bit_cast compares floating point values exactly
  REQUIRE(std::bit_cast<std::uint64_t>(roundTrip(0.1)) == std::bit_cast<std::uint64_t>(0.1));
  REQUIRE(std::bit_cast<std::uint32_t>(roundTrip(0.1F)) == std::bit_cast<std::uint32_t>(0.1F));
  REQUIRE(roundTrip(std::string{ "two words" }) == "two words");
  REQUIRE(roundTrip(Speed::Medium) == Speed::Medium);
  REQUIRE(roundTrip(std::vector<int>{ 100, 200, 300 }) == std::vector<int>{ 100, 200, 300 });
  REQUIRE(roundTrip(std::vector<double>{ 0.5, 1.5 }) == std::vector<double>{ 0.5, 1.5 });
  REQUIRE(roundTrip(std::vector<std::string>{ "ab", "cd" }) ==
          std::vector<std::string>{ "ab", "cd" });
  REQUIRE(roundTrip(std::vector<int>{}).empty());
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Boolean option without a value is true", "[program_options]") {
  const auto args = parse(ProgramDescription("flag test").declareOption<bool>("verbose", "", false),
                          { "--verbose" });
  REQUIRE(args.get<bool>("verbose"));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Boolean option accepts true, false, 1 and 0", "[program_options]") {
  const auto get = [](const char* arg) {
    return parse(ProgramDescription("bool test").declareOption<bool>("flag", "", false), { arg })
        .get<bool>("flag");
  };
  REQUIRE(get("--flag=true"));
  REQUIRE(get("--flag=1"));
  REQUIRE_FALSE(get("--flag=false"));
  REQUIRE_FALSE(get("--flag=0"));
  REQUIRE_THROWS(get("--flag=yes"));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Non-boolean option without a value is not allowed", "[program_options]") {
  REQUIRE_THROWS(parse(ProgramDescription("missing value test").declareOption<int>("key", "", 1),
                       { "--key" }));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Parses vectors from comma-separated values", "[program_options]") {
  const auto args = parse(ProgramDescription("vector parsing test")
                              .declareOption<std::vector<int>>("ints", "A list of integers")
                              .declareOption<std::vector<std::string>>("strs", "A list of strings"),
                          { "--ints=1,2,3,4,5", "--strs=apple,banana,cherry" });
  REQUIRE(args.get<std::vector<int>>("ints") == std::vector<int>{ 1, 2, 3, 4, 5 });
  REQUIRE(args.get<std::vector<std::string>>("strs") ==
          std::vector<std::string>{ "apple", "banana", "cherry" });
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Vectors with an unparsable element are not allowed", "[program_options]") {
  const auto args = parse(ProgramDescription("bad element test")
                              .declareOption<std::vector<int>>("ints", "A list of integers"),
                          { "--ints=1,x,3" });
  REQUIRE_THROWS(args.get<std::vector<int>>("ints"));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Enum value is parsed from command line string", "[program_options]") {
  const auto args =
      parse(ProgramDescription("enum parsing test").declareOption<Speed>("speed", "", Speed::Slow),
            { "--speed=Fast" });
  REQUIRE(args.get<Speed>("speed") == Speed::Fast);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Invalid enum strings cannot be passed as enum values", "[program_options]") {
  const auto args = parse(ProgramDescription("invalid enum test").declareOption<Speed>("speed", ""),
                          { "--speed=Turbo" });
  REQUIRE_THROWS(args.get<Speed>("speed"));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Arguments after '--' are left unparsed in rest()", "[program_options]") {
  const auto args = parse(ProgramDescription("trailing test").declareOption<int>("key", "", 1),
                          { "--key=2", "--", "--key=3", "value" });
  REQUIRE(args.get<int>("key") == 2);
  REQUIRE(std::ranges::equal(args.rest(),
                             std::vector<std::string_view>{ "program_name", "--key=3", "value" }));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("parseKnown leaves undeclared arguments for another parser", "[program_options]") {
  auto argv = std::vector<const char*>{ "program_name", "--b=2", "--a=1", "--", "x" };
  const auto first = ProgramDescription("first")
                         .declareOption<int>("a", "", 0)
                         .parseKnown(static_cast<int>(argv.size()), argv.data());
  REQUIRE(first.get<int>("a") == 1);
  REQUIRE(std::ranges::equal(first.rest(),
                             std::vector<std::string_view>{ "program_name", "--b=2", "--", "x" }));

  const auto second = ProgramDescription("second")
                          .declareOption<int>("b", "", 0)
                          .parse(static_cast<int>(first.rest().size()), first.rest().data());
  REQUIRE(second.get<int>("b") == 2);
  REQUIRE(std::ranges::equal(second.rest(), std::vector<std::string_view>{ "program_name", "x" }));
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
