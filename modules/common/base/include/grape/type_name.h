//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

#pragma once

#include <string_view>

namespace grape {

/// @return user-readable name for specified type
template <typename T>
constexpr auto getTypeName() -> std::string_view {
  constexpr std::string_view FUNCTION_NAME = __PRETTY_FUNCTION__;
  constexpr std::string_view PREFIX = "T = ";
  constexpr auto START = FUNCTION_NAME.find(PREFIX) + PREFIX.size();
  constexpr auto END = FUNCTION_NAME.find_first_of("];", START);
  return FUNCTION_NAME.substr(START, END - START);
}

}  // namespace grape
