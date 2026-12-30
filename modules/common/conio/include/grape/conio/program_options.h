//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

#pragma once

#include <charconv>
#include <concepts>
#include <flat_map>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

#include "grape/compiler_attributes.h"
#include "grape/exception.h"
#include "grape/type_name.h"
#include "grape/utils/enums.h"

namespace grape::conio {

namespace detail {

template <typename T>
inline constexpr bool IS_VECTOR = false;

template <typename T>
inline constexpr bool IS_VECTOR<std::vector<T>> = true;

// char is excluded as std::format writes it as a character but std::from_chars reads a number
template <typename T>
concept ScalarOptionValue = std::same_as<T, std::string> || std::is_enum_v<T> ||
                            (std::is_arithmetic_v<T> && not std::same_as<T, char>);

}  // namespace detail

//=================================================================================================
/// Types a command line option can hold: strings, booleans, numbers, enums, and vectors of these.
/// Vectors are written as comma-separated values, eg: --cpus=1,2,3
template <typename T>
concept OptionValue = detail::ScalarOptionValue<T> ||
                      (detail::IS_VECTOR<T> && detail::ScalarOptionValue<typename T::value_type>);

namespace detail {

//-------------------------------------------------------------------------------------------------
template <OptionValue T>
auto toString(const T& value) -> std::string {
  if constexpr (IS_VECTOR<T>) {
    auto str = std::string{};
    for (const auto& elem : value) {
      if (not str.empty()) {
        str += ',';
      }
      str += toString<typename T::value_type>(elem);
    }
    return str;
  } else if constexpr (std::is_enum_v<T>) {
    return std::string{ enums::name(value) };
  } else {
    return std::format("{}", value);  // shortest form that round-trips through std::from_chars
  }
}

//-------------------------------------------------------------------------------------------------
template <OptionValue T>
auto fromString(std::string_view str) -> std::optional<T> {
  if constexpr (IS_VECTOR<T>) {
    auto vec = T{};
    if (str.empty()) {
      return vec;
    }
    for (const auto elem : std::views::split(str, ',')) {
      auto value = fromString<typename T::value_type>(std::string_view{ elem });
      if (not value) {
        return std::nullopt;
      }
      vec.push_back(std::move(*value));
    }
    return vec;
  } else if constexpr (std::same_as<T, std::string>) {
    return std::string{ str };
  } else if constexpr (std::same_as<T, bool>) {
    if (str == "true" or str == "1") {
      return true;
    }
    if (str == "false" or str == "0") {
      return false;
    }
    return std::nullopt;
  } else if constexpr (std::is_enum_v<T>) {
    return enums::cast<T>(str);
  } else {
    auto value = T{};
    const auto* const first = std::to_address(str.begin());
    const auto* const last = std::to_address(str.end());
    const auto [ptr, ec] = std::from_chars(first, last, value);
    if (ec != std::errc{} or ptr != last) {
      return std::nullopt;
    }
    return value;
  }
}

}  // namespace detail

//=================================================================================================
/// Command line arguments of an application. Created by ProgramDescription.
class ProgramOptions {
public:
  /// Get the value for an option. Throws if the option is undeclared, was declared with a
  /// different type, or has a value that does not parse as T.
  /// @param key The option (without the '--').
  template <OptionValue T>
  [[nodiscard]] auto get(std::string_view key) const -> T;

  /// @return Arguments not consumed, starting with the program name. See ProgramDescription.
  [[nodiscard]] auto rest() const GRAPE_LIFETIMEBOUND -> std::span<const char* const> {
    return rest_;
  }

private:
  friend class ProgramDescription;

  struct Value {
    std::string text;
    std::string_view type;
  };

  ProgramOptions(std::flat_map<std::string, Value, std::less<>>&& values,
                 std::vector<const char*>&& rest);

  std::flat_map<std::string, Value, std::less<>> values_;
  std::vector<const char*> rest_;
};

//=================================================================================================
/// Define online help and supported command line arguments for an application.
///
/// Features:
/// - Enforces that every supported command line option is declared and described exactly once
/// - Throws if a required option is missing, or (with parse()) an undeclared option is given
/// - Arguments after '--' are not parsed, and are available from ProgramOptions::rest()
/// - Throws if value types are mismatched between where they are declared and where they are used
/// - '--help' prints the help text and exits the program successfully
/// - A boolean option given without a value, eg: '--verbose', is true
/// See example program for usage
class ProgramDescription {
public:
  /// @param brief A brief text describing the application
  explicit ProgramDescription(std::string_view brief);

  /// Declare a required command line option (--key=value)
  /// @return Reference to self. Enables daisy-chained calls
  template <OptionValue T>
  auto declareOption(this auto&& self GRAPE_LIFETIMEBOUND, std::string_view key,
                     std::string_view brief) -> decltype(auto);

  /// Declare an optional command line option (--key=value)
  /// @param default_value Value to use if the option is not specified on the command line
  /// @return Reference to self. Enables daisy-chained calls
  template <OptionValue T>
  auto declareOption(this auto&& self GRAPE_LIFETIMEBOUND, std::string_view key,
                     std::string_view brief, const T& default_value) -> decltype(auto);

  /// Parses command line options. Throws on error. On '--help', prints help and exits.
  /// Arguments after '--' are left in ProgramOptions::rest(), and any other undeclared argument
  /// throws.
  /// @param argc Number of arguments on the command line
  /// @param argv Arguments, the first being the program name
  [[nodiscard]] auto parse(int argc, const char* const* argv) && -> ProgramOptions;

  /// As parse(), but undeclared arguments are left in ProgramOptions::rest() along with '--' and
  /// what follows it. Use where other parsers share the command line: they can parse rest().
  [[nodiscard]] auto parseKnown(int argc, const char* const* argv) && -> ProgramOptions;

private:
  struct Declared {
    ProgramOptions::Value value;
    bool is_required{ false };
    bool is_specified{ false };
  };

  void declare(std::string_view key, std::string_view brief, std::string_view type,
               std::optional<std::string> default_text);
  auto parseArgs(int argc, const char* const* argv, bool strict) -> ProgramOptions;

  std::flat_map<std::string, Declared, std::less<>> options_;
  std::string help_text_;
};

//-------------------------------------------------------------------------------------------------
template <OptionValue T>
auto ProgramDescription::declareOption(this auto&& self, std::string_view key,
                                       std::string_view brief) -> decltype(auto) {
  self.declare(key, brief, getTypeName<T>(), std::nullopt);
  return std::forward<decltype(self)>(self);
}

//-------------------------------------------------------------------------------------------------
template <OptionValue T>
auto ProgramDescription::declareOption(this auto&& self, std::string_view key,
                                       std::string_view brief, const T& default_value)
    -> decltype(auto) {
  self.declare(key, brief, getTypeName<T>(), detail::toString(default_value));
  return std::forward<decltype(self)>(self);
}

//-------------------------------------------------------------------------------------------------
template <OptionValue T>
auto ProgramOptions::get(std::string_view key) const -> T {
  const auto it = values_.find(key);
  if (it == values_.end()) {
    panic(std::format("Undeclared option: {}", key));
  }
  if (it->second.type != getTypeName<T>()) {
    panic(std::format("Type mismatch for option: {}", key));
  }
  auto value = detail::fromString<T>(it->second.text);
  if (not value) {
    panic(std::format("Unparsable option: {}={}", key, it->second.text));
  }
  return std::move(*value);
}

}  // namespace grape::conio
