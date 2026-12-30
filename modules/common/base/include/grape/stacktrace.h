//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

#pragma once

#include <span>
#include <string>
#include <vector>

#include "grape/compiler_attributes.h"

namespace grape {

//=================================================================================================
/// Captures stack trace (similar to std::stacktrace)
/// @todo Deprecate when compiler support for std::stacktrace becomes available
class StackTrace {
public:
  [[nodiscard]] static auto current() -> StackTrace;
  [[nodiscard]] auto trace() const GRAPE_LIFETIMEBOUND -> std::span<const std::string>;

private:
  static constexpr auto MAX_FRAMES = 16U;
  std::vector<std::string> symbol_list_;
};
}  // namespace grape
