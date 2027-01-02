//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <chrono>
#include <cstddef>
#include <format>
#include <optional>
#include <span>
#include <string>

#include "catch2/catch_test_macros.hpp"
#include "catch2/matchers/catch_matchers_floating_point.hpp"
#include "grape/nav_interface/estimate_monitor.h"
#include "grape/nav_interface/rings.h"
#include "grape/nav_interface/types.h"

namespace {

namespace nav_interface = grape::nav_interface;
namespace rings = grape::nav_interface::rings;
using Status = grape::spmcq::Reader::Status;
using grape::nav_interface::Estimate;
using grape::nav_interface::EstimateMonitor;
using Clock = std::chrono::steady_clock;

// NOLINTBEGIN(bugprone-unchecked-optional-access)

//-------------------------------------------------------------------------------------------------
/// Rings are system-wide: tests must not collide with a running node, or with each other
auto uniqueName() -> std::string {
  return std::format("nav_rings_test_{}",
                     std::chrono::system_clock::now().time_since_epoch().count());
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Frames cross a ring intact", "[nav_interface][rings]") {
  const auto name = uniqueName();
  auto writer = rings::createWriter<nav_interface::BaroSample>(name);
  REQUIRE(writer.has_value());
  auto reader = rings::connectReader<nav_interface::BaroSample>(name);
  REQUIRE(reader.has_value());

  const auto sent = nav_interface::BaroSample{
    .time = nav_interface::Timestamp{ std::chrono::seconds{ 3 } },
    .altitude = 10.,
  };
  rings::write(*writer, sent);
  const auto received = rings::read<nav_interface::BaroSample>(*reader);
  REQUIRE(received.has_value());
  CHECK(received->time == sent.time);
  CHECK_THAT(received->altitude, Catch::Matchers::WithinULP(sent.altitude, 0));
  CHECK(rings::read<nav_interface::BaroSample>(*reader).error() == Status::Empty);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A ring of another format is refused", "[nav_interface][rings]") {
  static constexpr auto LENGTH = sizeof(nav_interface::BaroSample);
  const auto is_accepted = [](const std::string& tag, std::size_t frame_length) -> bool {
    const auto name = uniqueName();
    const auto writer = grape::spmcq::Writer::create(
        name, { .frame_length = frame_length, .num_frames = 4 }, std::as_bytes(std::span{ tag }));
    REQUIRE(writer.has_value());
    return rings::connectReader<nav_interface::BaroSample>(name).has_value();
  };
  CHECK(is_accepted(rings::formatTag<nav_interface::BaroSample>(), LENGTH));
  CHECK_FALSE(is_accepted(rings::formatTag<nav_interface::MagSample>(), LENGTH));
  // From shorter frames, read() would read across frames
  CHECK_FALSE(is_accepted(rings::formatTag<nav_interface::BaroSample>(), LENGTH - 1));
}

//-------------------------------------------------------------------------------------------------
auto estimateAt(Clock::time_point time) -> Estimate {
  auto estimate = Estimate{};
  estimate.time = time;
  return estimate;
}

//-------------------------------------------------------------------------------------------------
auto latestTime(EstimateMonitor& monitor) -> std::optional<Clock::time_point> {
  return monitor.latest().transform([](const Estimate& estimate) { return estimate.time; });
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Estimate monitor reports the newest recent estimate", "[nav_interface]") {
  const auto name = uniqueName();
  auto monitor = EstimateMonitor{ name };
  CHECK_FALSE(latestTime(monitor).has_value());  // no estimator

  const auto now = Clock::now();
  {
    auto writer = rings::createWriter<Estimate>(name);
    REQUIRE(writer.has_value());
    CHECK_FALSE(latestTime(monitor).has_value());  // no estimate yet
    rings::write(*writer, estimateAt(now - std::chrono::milliseconds{ 1 }));
    rings::write(*writer, estimateAt(now));
    CHECK(latestTime(monitor) == now);
    CHECK(latestTime(monitor) == now);  // still recent
  }
  auto writer = rings::createWriter<Estimate>(name);  // the estimator restarts
  REQUIRE(writer.has_value());
  CHECK(latestTime(monitor) == now);
  const auto later = now + std::chrono::milliseconds{ 1 };
  rings::write(*writer, estimateAt(later));
  CHECK(latestTime(monitor) == later);

  rings::write(*writer, estimateAt(now - (2 * EstimateMonitor::MAX_AGE)));
  CHECK_FALSE(latestTime(monitor).has_value());  // too old
}

// NOLINTEND(bugprone-unchecked-optional-access)

}  // namespace
