//=================================================================================================
// Copyright (C) 2024 GRAPE Contributors
//=================================================================================================

#pragma once

#include <array>
#include <cstddef>
#include <string_view>

namespace grape::enums::detail {

/// Uses compiler-specific magic to extract a string representing an enumeration at compile-time
template <auto E>
consteval auto extractEnumeratorName() -> std::string_view {
  const std::string_view func_name = __PRETTY_FUNCTION__;

#ifdef __clang__
  const std::string_view start_token = "[E = ";
  const std::string_view end_token = "]";
#elif defined(__GNUC__) || defined(__GNUG__)
  const std::string_view start_token = "with auto E = ";
  const std::string_view end_token = ";";
#else
#error "Unsupported compiler. Use GCC or Clang"
#endif
  // An enumerator is printed as 'scope::Enum::Name', and any other value as '(scope::Enum)number'.
  // Anonymous namespaces in the scope may be printed in parentheses too.
  const auto start = func_name.find(start_token) + start_token.size();
  const auto value = func_name.substr(start, func_name.find(end_token, start) - start);
  const auto separator = value.rfind("::");
  if (separator == std::string_view::npos or value.find(')', separator) != std::string_view::npos) {
    return "";
  }
  return value.substr(separator + 2);
}

/// Wrapper that extracts enum names and puts them in static storage as uniquely named variables
template <auto E>
struct NameStorage {
  static constexpr auto NAME = extractEnumeratorName<E>();

  static constexpr auto makeArray() -> std::array<char, NAME.size()> {
    std::array<char, NAME.size()> result{};
    for (std::size_t i = 0; i < NAME.size(); ++i) {
      result.at(i) = NAME.at(i);
    }
    return result;
  }

  static constexpr auto VALUE = makeArray();
};

template <auto E>
consteval auto extractAndAllocateEnumeratorName() -> std::string_view {
  return { NameStorage<E>::VALUE.data(), NameStorage<E>::VALUE.size() };
}

}  // namespace grape::enums::detail
