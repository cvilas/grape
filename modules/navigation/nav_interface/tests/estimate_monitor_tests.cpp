//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#include <chrono>
#include <format>
#include <optional>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "grape/nav_interface/estimate_monitor.h"
#include "grape/nav_interface/rings.h"
#include "grape/nav_interface/types.h"

namespace {

namespace rings = grape::nav_interface::rings;
using grape::nav_interface::Estimate;
using grape::nav_interface::EstimateMonitor;
using Clock = std::chrono::steady_clock;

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
  const auto name = std::format("nav_monitor_test_{}",
                                std::chrono::system_clock::now().time_since_epoch().count());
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

}  // namespace
