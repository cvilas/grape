//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/log/formatters/default_formatter.h"

#include <chrono>
#include <format>
#include <ranges>
#include <string>
#include <string_view>

#include "grape/log/severity.h"
#include "grape/wall_clock.h"

namespace grape::log {

namespace {

//-------------------------------------------------------------------------------------------------
// Returns tp as "YYYY-MM-DD HH:MM:SS.nnnnnnnnn" (UTC), the same text as std::format("{}", tp).
// std::chrono formatting is slow, so it runs only when the second changes; nanoseconds are written
// in place. The view is valid until the calling thread's next call.
auto formatTimestamp(const WallClock::TimePoint& tp) -> std::string_view {
  static constexpr auto NANOS_DIGITS = 9;
  static constexpr auto BASE = 10;
  thread_local auto cached_second = std::chrono::sys_seconds::min();
  thread_local auto text = std::string{};

  const auto second = std::chrono::floor<std::chrono::seconds>(tp);
  if (second != cached_second) {
    cached_second = second;
    text = std::format("{:%F %T}.000000000", second);
  }
  auto nanos = (tp - second).count();
  for (auto& digit : text | std::views::reverse | std::views::take(NANOS_DIGITS)) {
    digit = static_cast<char>('0' + (nanos % BASE));
    nanos /= BASE;
  }
  return text;
}

}  // namespace

//-------------------------------------------------------------------------------------------------
auto DefaultFormatter::format(const Record& record) -> std::string {
  const auto timestamp = formatTimestamp(record.timestamp);
  const auto path = std::string_view(record.location.file_name());
  const auto file_name = path.substr(path.rfind('/') + 1);  // npos + 1 is 0: no '/', whole path
  return std::format("[{}] [{}] [{}] [{}:{}] {}", timestamp, record.logger_name,
                     toString(record.severity), file_name, record.location.line(),
                     record.message.str());
}

}  // namespace grape::log
