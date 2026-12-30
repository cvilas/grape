//=================================================================================================
// Copyright (C) 2024 GRAPE Contributors
//=================================================================================================

/// This header provides a basic implementation of static reflection for enums.
/// Implementation builds upon the idea presented here: https://godbolt.org/z/jx6vzPjnW as a
/// comment in the following discussion thread on Reddit:
/// https://www.reddit.com/r/cpp_questions/comments/1fdwn7x/meta_programming_magic_for_enum_names/
///
/// For advanced reflection support for enums
/// - Use conjure_enum (https://github.com/fix8mt/conjure_enum)
/// - Wait for C++26 when reflections become part of the standard!

#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>

#include "grape/utils/detail/enums_detail.h"

namespace grape::enums {

//-------------------------------------------------------------------------------------------------
/// Sets default range of values an enum can take. Enumerators outside the range have no name. Users
/// can override with a specialisation for the type as follows (also see example programs)
///
/// enum class Color { Red = -2, Green, Blue, Black, White };
///
/// template <>
/// struct grape::enums::Range<Color> {
///   static constexpr int MIN = -2;
///   static constexpr int MAX = 2;
/// };
///
template <typename Enum>
  requires std::is_scoped_enum_v<Enum>
struct Range {
  static constexpr int MIN = 0;
  static constexpr int MAX = 7;
};

//-------------------------------------------------------------------------------------------------
/// Generates a list containing string representations for values in an enum type
template <typename Enum>
  requires std::is_scoped_enum_v<Enum>
inline constexpr auto NAMES_LIST = []<int... Offsets>(std::integer_sequence<int, Offsets...>) {
  static constexpr auto MIN = Range<Enum>::MIN;
  static constexpr auto MAX = Range<Enum>::MAX;
  if constexpr (std::in_range<std::underlying_type_t<Enum>>(MAX + 1)) {
    static_assert(detail::extractEnumeratorName<static_cast<Enum>(MAX + 1)>().empty(),
                  "The enum has values above Range::MAX. Specialise grape::enums::Range for it");
  }
  return std::array{
    detail::extractAndAllocateEnumeratorName<static_cast<Enum>(MIN + Offsets)>()...
  };
}(std::make_integer_sequence<int, Range<Enum>::MAX - Range<Enum>::MIN + 1>{});

//-------------------------------------------------------------------------------------------------
/// Returns the string representation for a value in an enumeration
template <typename Enum>
  requires std::is_scoped_enum_v<Enum>
constexpr auto name(Enum val) -> std::string_view {
  const auto idx = static_cast<std::size_t>(static_cast<int>(val) - Range<Enum>::MIN);
  if (idx < NAMES_LIST<Enum>.size()) {
    return NAMES_LIST<Enum>.at(idx);
  }
  return "";
}

//-------------------------------------------------------------------------------------------------
/// Returns the enumeration from string representation.
template <typename Enum>
  requires std::is_scoped_enum_v<Enum>
constexpr auto cast(std::string_view str_name) -> std::optional<Enum> {
  auto value = Range<Enum>::MIN;
  for (const auto& name : NAMES_LIST<Enum>) {
    // values in the range that are not enumerators have empty names
    if (name == str_name and not name.empty()) {
      // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
      return static_cast<Enum>(value);
    }
    ++value;
  }
  return std::nullopt;
}

}  // namespace grape::enums
