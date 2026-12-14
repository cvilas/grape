//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

#pragma once

#include <string>

#include "grape/log/record.h"

namespace grape::log {

/// Default log formatter implementation. Formats a record as
/// "[timestamp] [logger] [severity] [file:line] message"
struct DefaultFormatter {
  static auto format(const Record& record) -> std::string;
};

}  // namespace grape::log
