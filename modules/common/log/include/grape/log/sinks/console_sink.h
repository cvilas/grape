//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

#pragma once

#include <cstdio>
#include <format>
#include <iterator>
#include <span>
#include <string>

#include <unistd.h>

#include "grape/log/record.h"
#include "grape/log/sinks/sink.h"

namespace grape::log {

/// Log sink that just writes to standard error output
template <Formatter F>
class ConsoleSink final : public Sink {
public:
  /// Writes the batch to standard error in one go, colored by severity if going to a terminal
  void write(std::span<const Record> records) override {
    static constexpr auto RESET_COLOR = "\033[0m";
    const auto is_tty = (::isatty(STDERR_FILENO) != 0);
    buffer_.clear();
    for (const auto& rec : records) {
      if (is_tty) {
        std::format_to(std::back_inserter(buffer_), "{}{}{}\n", color(rec.severity), F::format(rec),
                       RESET_COLOR);
      } else {
        buffer_ += F::format(rec);
        buffer_ += '\n';
      }
    }
    (void)std::fwrite(buffer_.data(), 1, buffer_.size(), stderr);
  }

private:
  static constexpr auto color(Severity sev) -> const char* {
    switch (sev) {
        // clang-format off
      case Severity::Critical: return "\033[37;41m";  // white on red
      case Severity::Error: return "\033[31m";        // red
      case Severity::Warn: return "\033[33m";         // yellow
      case Severity::Note: [[fallthrough]];
      case Severity::Info: [[fallthrough]];
      case Severity::Debug: return "";
        // clang-format on
    }
    return "";
  }

  std::string buffer_;
};
}  // namespace grape::log
