//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <string>
#include <string_view>
#include <utility>

#include "catch2/catch_test_macros.hpp"
#include "catch2/matchers/catch_matchers_exception.hpp"
#include "catch2/matchers/catch_matchers_floating_point.hpp"
#include "grape/exception.h"
#include "grape/script/script.h"

namespace {

using grape::script::ConfigScript;
using grape::script::ConfigTable;

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

// test configuration script
constexpr std::string_view TEST_CONFIG = R"(
name = "Jane Smith"
age = 65
is_qualified = true

nested_table = {
  nested_nested_table = {
    radius = 2.156,
    circumference = 2 * math.pi * 2.156,
  }
}

test_array = {90, 28, 16}

)";

//-------------------------------------------------------------------------------------------------
TEST_CASE("[configuration script tests]", "[script]") {
  const auto script = ConfigScript::fromString(TEST_CONFIG);
  const auto root_table = script.table();

  SECTION("can parse all supported types") {
    // string
    const auto name = root_table.read<std::string>("name");
    CHECK(name.has_value());
    CHECK(name.value() == "Jane Smith");

    // bool
    const auto is_qualified = root_table.read<bool>("is_qualified");
    CHECK(is_qualified.has_value());
    CHECK(is_qualified.value() == true);

    // int
    const auto age = root_table.read<int>("age");
    CHECK(age.has_value());
    CHECK(age.value() == 65);

    // table
    const auto table = root_table.read<ConfigTable>("nested_table.nested_nested_table");
    CHECK(table.has_value());

    // float. Also reads from a nested table
    static constexpr auto EPSILON = 0.0001;
    static constexpr auto EXPECTED_RADIUS = 2.156;
    const auto radius = table.value().read<float>("radius");
    CHECK(radius.has_value());
    CHECK_THAT(static_cast<double>(radius.value()),
               Catch::Matchers::WithinRel(EXPECTED_RADIUS, EPSILON));

    // reads math expressions
    const auto circ = table.value().read<float>("circumference");
    static constexpr auto EXPECTED_CIRC = 2. * std::numbers::pi * EXPECTED_RADIUS;
    CHECK(circ.has_value());

    CHECK_THAT(static_cast<double>(circ.value()),
               Catch::Matchers::WithinRel(EXPECTED_CIRC, EPSILON));

    // double keeps the full precision of a Lua number
    const auto circ_double = table.value().read<double>("circumference");
    CHECK(circ_double.has_value());
    CHECK_THAT(circ_double.value(), Catch::Matchers::WithinULP(EXPECTED_CIRC, 0));

    // double from an array
    const auto double_from_array =
        root_table.read<ConfigTable>("test_array").value().read<double>(1);
    CHECK(double_from_array.has_value());
    CHECK_THAT(double_from_array.value(), Catch::Matchers::WithinULP(28., 0));

    // array of values
    const auto array_result = root_table.read<ConfigTable>("test_array");
    CHECK(array_result.has_value());
    const auto& array = array_result.value();
    const auto sz = array.size();
    CHECK(sz == 3);
    const auto expected = std::array<int, 3>{ 90, 28, 16 };
    for (std::size_t i = 0; i < sz; ++i) {
      const auto elem_result = array.read<int>(i);
      CHECK(elem_result.has_value());
      const auto& elem = elem_result.value();
      CHECK(expected.at(i) == elem);
    }

    // invalid array index returns error
    const auto elem_result = array.read<int>(sz);
    CHECK(not elem_result.has_value());
    CHECK(elem_result.error() == ConfigTable::Error::NotFound);
  }

  SECTION("trying to parse data as incomptible type returns error") {
    // bool from string
    const auto bool_from_string = root_table.read<bool>("name");
    CHECK(not bool_from_string.has_value());
    CHECK(bool_from_string.error() == ConfigTable::Error::Unparsable);

    // table from bool
    const auto table_from_bool = root_table.read<ConfigTable>("is_qualified");
    CHECK(not table_from_bool.has_value());
    CHECK(table_from_bool.error() == ConfigTable::Error::Unparsable);

    // string from float
    const auto table = root_table.read<ConfigTable>("nested_table.nested_nested_table");
    CHECK(table.has_value());
    const auto string_from_float = table.value().read<std::string>("radius");
    CHECK(not string_from_float.has_value());
    CHECK(string_from_float.error() == ConfigTable::Error::Unparsable);
  }

  SECTION("trying to parse non-existant key returns error") {
    // test invalid key
    const auto entry1 = root_table.read<bool>("non-existant-key");
    CHECK(entry1.error() == ConfigTable::Error::NotFound);

    // test dereferencing a valid key as a sub-table
    const auto entry2 = root_table.read<bool>("name.non-existant-key");
    CHECK(entry2.error() == ConfigTable::Error::Unparsable);
  }

  SECTION("readOrThrow returns tables and array elements") {
    const auto table = root_table.readOrThrow<ConfigTable>("nested_table.nested_nested_table");
    CHECK(table.read<float>("radius").has_value());

    const auto array = root_table.readOrThrow<ConfigTable>("test_array");
    CHECK(array.readOrThrow<int>(1) == 28);
  }

  SECTION("readOrThrow throws on error") {
    CHECK_THROWS_AS(root_table.readOrThrow<ConfigTable>("non-existant-key"), grape::Exception);
    const auto array = root_table.readOrThrow<ConfigTable>("test_array");
    CHECK_THROWS_AS(array.readOrThrow<int>(array.size()), grape::Exception);
    CHECK_THROWS_AS(array.readOrThrow<std::string>(0), grape::Exception);
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("errroneous script throws exception", "[script]") {
  static constexpr std::string_view ERROR_SCRIPT = R"(
    name = "Jane Smith", -- syntax error: ',' character
  )";

  CHECK_THROWS_AS(ConfigScript::fromString(ERROR_SCRIPT), grape::Exception);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("scripts that raise errors throw exceptions", "[script]") {
  CHECK_THROWS_AS(ConfigScript::fromString("error('message')"), grape::Exception);
  CHECK_THROWS_AS(ConfigScript::fromString("error({})"), grape::Exception);
  CHECK_THROWS_AS(ConfigScript::fromString("error()"), grape::Exception);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("scripts load from file", "[script]") {
  const auto path = std::filesystem::temp_directory_path() / "grape_script_test.lua";
  std::ofstream(path) << "value = 42";
  CHECK(ConfigScript::fromFile(path).table().read<int>("value") == 42);
  std::filesystem::remove(path);
  CHECK_THROWS_AS(ConfigScript::fromFile(path), grape::Exception);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("integers are read only if they fit the requested type", "[script]") {
  const auto table = ConfigScript::fromString(R"(
    whole = 65.0
    fraction = 3.7
    negative = -1
    too_large = 65536
    huge = 1e10
    not_a_number = 0/0
    max = math.maxinteger
    text = "10"
  )")
                         .table();

  CHECK(table.read<int>("whole") == 65);
  CHECK(table.read<std::int64_t>("max") == INT64_MAX);
  CHECK(table.read<std::int8_t>("negative") == -1);
  CHECK(table.read<int>("too_large") == 65536);

  const auto unparsable = std::unexpected(ConfigTable::Error::Unparsable);
  CHECK(table.read<int>("fraction") == unparsable);
  CHECK(table.read<unsigned int>("negative") == unparsable);
  CHECK(table.read<std::uint16_t>("too_large") == unparsable);
  CHECK(table.read<int>("huge") == unparsable);
  CHECK(table.read<int>("not_a_number") == unparsable);
  CHECK(table.read<int>("text") == unparsable);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("strings keep embedded null characters", "[script]") {
  const auto table = ConfigScript::fromString(R"(text = "ab\0cd")").table();
  CHECK(table.read<std::string>("text") == std::string("ab\0cd", 5));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("standard libraries are not part of the configuration", "[script]") {
  const auto table = ConfigScript::fromString("a = math.abs(-1); _G.b = 2").table();
  const auto not_found = std::unexpected(ConfigTable::Error::NotFound);
  CHECK(table.read<bool>("debug") == not_found);
  CHECK(table.read<std::string>("_VERSION") == not_found);
  CHECK(table.readOrThrow<int>("a") == 1);
  CHECK(table.readOrThrow<int>("b") == 2);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("metamethods do not run when reading", "[script]") {
  const auto table = ConfigScript::fromString(R"(
    a = 1
    setmetatable(_G, { __index = function(_, key) error("undefined " .. key) end })
  )")
                         .table();
  CHECK(table.read<int>("a") == 1);
  CHECK(table.read<int>("missing") == std::unexpected(ConfigTable::Error::NotFound));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("errors name the full path to the value", "[script]") {
  using Catch::Matchers::Message;
  const auto root = ConfigScript::fromString("robots = { { pose = { x = 'one' } } }").table();
  const auto robots = root.readOrThrow<ConfigTable>("robots");
  const auto pose = robots.readOrThrow<ConfigTable>(0).readOrThrow<ConfigTable>("pose");
  CHECK_THROWS_MATCHES(pose.readOrThrow<float>("x"), grape::Exception,
                       Message("Error reading robots[0].pose.x: Unparsable"));
  CHECK_THROWS_MATCHES(robots.readOrThrow<ConfigTable>(1), grape::Exception,
                       Message("Error reading robots[1]: NotFound"));
  CHECK_THROWS_MATCHES(root.readOrThrow<int>("missing"), grape::Exception,
                       Message("Error reading missing: NotFound"));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("tables outlive the script object", "[script]") {
  auto table = ConfigScript::fromString("inner = { value = 1 }").table();
  const auto moved = std::move(table);
  CHECK(moved.readOrThrow<ConfigTable>("inner").read<int>("value") == 1);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
