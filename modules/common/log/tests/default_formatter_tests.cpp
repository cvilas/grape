//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <string>

#include "catch2/catch_test_macros.hpp"
#include "grape/log/formatters/default_formatter.h"
#include "grape/log/record.h"
#include "grape/log/severity.h"
#include "grape/wall_clock.h"

namespace {

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

// The text DefaultFormatter produced before it was optimised. Its output must not change.
auto referenceFormat(const grape::log::Record& record) -> std::string {
  const auto file_name = std::filesystem::path(record.location.file_name()).filename().string();
  return std::format("[{}] [{}] [{}] [{}:{}] {}", record.timestamp, record.logger_name,
                     toString(record.severity), file_name, record.location.line(),
                     record.message.cStr());
}

auto makeRecord(std::int64_t nanos) -> grape::log::Record {
  return {
    .timestamp{ grape::WallClock::fromNanos(nanos) },
    .location{ std::source_location::current() },
    .logger_name{ "test_logger" },
    .message{ "value {}", nanos },
    .severity = grape::log::Severity::Info,
  };
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Default formatter output matches std::format", "[log]") {
  constexpr auto NS_PER_S = std::int64_t{ 1'000'000'000 };
  const auto now = grape::WallClock::toNanos(grape::WallClock::now());

  // Within a second, across second boundaries, and going back in time, as records from different
  // threads can. Each step must use the record's own second, not the cached one.
  const auto times = {
    now,                                             //
    now + 1,                                         //
    (now / NS_PER_S) * NS_PER_S,                     // whole second: nanoseconds are all zeros
    ((now / NS_PER_S) * NS_PER_S) - 1,               // previous second, .999999999
    now + NS_PER_S,                                  //
    now - (3600 * NS_PER_S),                         // an hour earlier
    now + (86'400 * NS_PER_S),                       // next day
    std::int64_t{ 0 },                               // epoch
    (std::int64_t{ 951'782'400 } * NS_PER_S) + 123,  // 2000-02-29, leap day
  };
  for (const auto nanos : times) {
    const auto record = makeRecord(nanos);
    CAPTURE(nanos);
    REQUIRE(grape::log::DefaultFormatter::format(record) == referenceFormat(record));
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Default formatter output matches std::format over many seconds", "[log]") {
  constexpr auto STEP_NS = std::int64_t{ 7'654'321 };  // not a divisor of a second
  constexpr auto STEPS = 2000;                         // about 15 seconds
  const auto start = grape::WallClock::toNanos(grape::WallClock::now());
  for (auto i = 0; i < STEPS; ++i) {
    const auto record = makeRecord(start + (i * STEP_NS));
    REQUIRE(grape::log::DefaultFormatter::format(record) == referenceFormat(record));
  }
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
