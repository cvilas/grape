//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <algorithm>
#include <array>
#include <thread>

#include "catch2/catch_test_macros.hpp"
#include "grape/clock/clock_broadcaster.h"
#include "grape/clock/follower_clock.h"
#include "grape/exception.h"
#include "grape/wall_clock.h"

namespace {

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

// Compile-time checks: a failure breaks the build
using FollowerClock = grape::clock::FollowerClock;

// Clock properties
static_assert(not FollowerClock::IS_STEADY);
static_assert(std::is_same_v<FollowerClock::Duration::period, std::nano>);
static_assert(std::is_same_v<FollowerClock::Duration::rep, std::int64_t>);
static_assert(std::is_same_v<FollowerClock::TimePoint::clock, FollowerClock>);
static_assert(std::is_same_v<FollowerClock::TimePoint::duration, FollowerClock::Duration>);

// toNanos and fromNanos are inverses, including zero, negative and large values
static_assert([] {
  constexpr auto VALUES = std::array{ 0LL, 123456789LL, -123456789LL, 9223372036854775LL };
  return std::ranges::all_of(VALUES, [](auto nanos) {
    return FollowerClock::toNanos(FollowerClock::fromNanos(nanos)) == nanos;
  });
}());

// Time point arithmetic
static_assert(FollowerClock::toNanos(FollowerClock::fromNanos(1'000'000'000LL) +
                                     std::chrono::milliseconds(500)) == 1'500'000'000LL);
static_assert((FollowerClock::fromNanos(2'000'000'000LL) -
               FollowerClock::fromNanos(1'000'000'000LL))
                  .count() == 1'000'000'000LL);

//-------------------------------------------------------------------------------------------------
TEST_CASE("FollowerClock operation with broadcaster", "[clock]") {
  using namespace std::chrono_literals;

  static constexpr auto TICK_PERIOD = 10ms;
  const auto clock_name =
      std::format("test_clock_{}", grape::WallClock::now().time_since_epoch().count());

  // Create a driver in a background thread
  const auto driver_thread = [](const std::stop_token& st, const std::string& name) {
    try {
      const auto config = grape::clock::ClockBroadcaster::Config{ .name = name };
      auto driver = grape::clock::ClockBroadcaster(config);
      auto ego_time = grape::clock::FollowerClock::TimePoint{};
      while (not st.stop_requested()) {
        ego_time += TICK_PERIOD;
        driver.post(ego_time);
        std::this_thread::sleep_for(TICK_PERIOD);
      }
    } catch (...) {
      grape::Exception::print();
    }
  };

  const auto driver = std::jthread(driver_thread, clock_name);

  const auto clock = grape::clock::FollowerClock(clock_name);
  static constexpr auto MASTER_CLOCK_TIMEOUT = 10s;
  REQUIRE(clock.waitForNextTick(MASTER_CLOCK_TIMEOUT));

  // NOLINTBEGIN(bugprone-unchecked-optional-access)

  // sleepFor blocks until sufficient ticks have elapsed
  static constexpr auto SLEEP_DURATION = 30ms;
  const auto before = clock.now();
  clock.sleepFor(SLEEP_DURATION);
  const auto after = clock.now();
  REQUIRE(after >= before + SLEEP_DURATION);

  // sleepUntil blocks until the target time is reached
  const auto target = clock.now() + SLEEP_DURATION;
  clock.sleepUntil(target);
  REQUIRE(clock.now() >= target);

  // NOLINTEND(bugprone-unchecked-optional-access)
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
