//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <algorithm>
#include <array>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <expected>
#include <format>
#include <future>
#include <limits>
#include <optional>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include <pthread.h>
#include <sys/wait.h>
#include <unistd.h>

#include "catch2/catch_test_macros.hpp"
#include "grape/clock/clock_broadcaster.h"
#include "grape/clock/follower_clock.h"

namespace {

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

using namespace std::chrono_literals;
using grape::clock::ClockBroadcaster;
using grape::clock::FollowerClock;
using TimePoint = FollowerClock::TimePoint;

constexpr auto WAKE_TIMEOUT = 5s;     // for a follower that should wake
constexpr auto ASLEEP_PERIOD = 50ms;  // for a follower that should stay asleep

// toNanos and fromNanos are inverses
static_assert(std::ranges::all_of(
    std::array{ 0L, 123456789L, -123456789L, std::numeric_limits<std::int64_t>::max() },
    [](auto nanos) { return FollowerClock::toNanos(FollowerClock::fromNanos(nanos)) == nanos; }));

//-------------------------------------------------------------------------------------------------
auto uniqueClockName() -> std::string {
  static auto count = 0;
  return std::format("test_clock_{}_{}", ::getpid(), count++);
}

//-------------------------------------------------------------------------------------------------
auto errorOf(const std::expected<void, grape::Error>& result) -> std::string {
  return result ? "" : std::string(result.error().message());
}

//-------------------------------------------------------------------------------------------------
// Sleep in another thread. Declare before the broadcaster, whose destructor then ends the sleep if
// the test fails, so that the test doesn't hang
auto sleepAsync(const FollowerClock& clock, TimePoint until) {
  return std::async(std::launch::async, [&clock, until] { return clock.sleepUntil(until); });
}

//-------------------------------------------------------------------------------------------------
auto isAsleep(const auto& sleep, std::chrono::milliseconds timeout) -> bool {
  return sleep.wait_for(timeout) == std::future_status::timeout;
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Follower may start first, and sleeps until its time comes", "[clock]") {
  const auto name = uniqueClockName();
  const auto clock = FollowerClock(name);
  REQUIRE(errorOf(clock.waitForNextTick(1ms)) == "Timed out");

  auto sleep = sleepAsync(clock, TimePoint{ 10ms });
  auto broadcaster = ClockBroadcaster({ .name = name });
  broadcaster.post(TimePoint{ 9ms });
  REQUIRE(isAsleep(sleep, ASLEEP_PERIOD));
  broadcaster.post(TimePoint{ 11ms });
  REQUIRE_FALSE(isAsleep(sleep, WAKE_TIMEOUT));
  REQUIRE(sleep.get());
  REQUIRE(clock.now() == TimePoint{ 11ms });
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Each follower sleeps until its own time", "[clock]") {
  static constexpr auto NUM_FOLLOWERS = 8;
  const auto name = uniqueClockName();
  const auto clock = FollowerClock(name);
  auto sleeps = std::vector<std::future<std::expected<void, grape::Error>>>{};
  auto broadcaster = ClockBroadcaster({ .name = name });
  for (auto i = 1; i <= NUM_FOLLOWERS; ++i) {
    sleeps.push_back(sleepAsync(clock, TimePoint{ i * 1ms }));
  }
  for (auto i = 1; i <= NUM_FOLLOWERS; ++i) {
    REQUIRE(std::ranges::all_of(sleeps, [](const auto& sleep) { return isAsleep(sleep, 1ms); }));
    broadcaster.post(TimePoint{ i * 1ms });
    REQUIRE_FALSE(isAsleep(sleeps.front(), WAKE_TIMEOUT));
    REQUIRE(sleeps.front().get());
    sleeps.erase(sleeps.begin());
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Next tick is detected", "[clock]") {
  const auto name = uniqueClockName();
  const auto clock = FollowerClock(name);
  auto broadcaster = ClockBroadcaster({ .name = name });
  const auto ticker = std::jthread([&broadcaster](const std::stop_token& st) {
    while (not st.stop_requested()) {
      broadcaster.post(TimePoint{});  // a tick counts even if time stands still
      std::this_thread::sleep_for(1ms);
    }
  });
  REQUIRE(clock.waitForNextTick(WAKE_TIMEOUT));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Waits fail when the broadcaster stops", "[clock]") {
  const auto name = uniqueClockName();
  const auto clock = FollowerClock(name);
  auto sleep = std::future<std::expected<void, grape::Error>>{};
  auto broadcaster = std::optional<ClockBroadcaster>{};
  broadcaster.emplace(ClockBroadcaster::Config{ .name = name });
  sleep = sleepAsync(clock, TimePoint{ 1h });
  REQUIRE(isAsleep(sleep, ASLEEP_PERIOD));

  broadcaster.reset();
  REQUIRE_FALSE(isAsleep(sleep, WAKE_TIMEOUT));
  REQUIRE_FALSE(sleep.get());

  // Restarting doesn't revive the follower
  broadcaster.emplace(ClockBroadcaster::Config{ .name = name });
  broadcaster->post(TimePoint{ 1h });
  REQUIRE(errorOf(clock.sleepUntil(TimePoint{ 1h })) == "Clock broadcaster stopped or crashed");
  REQUIRE(errorOf(clock.waitForNextTick(1h)) == "Clock broadcaster stopped or crashed");
  REQUIRE(FollowerClock(name).sleepUntil(TimePoint{ 1h }));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Waits fail when the broadcaster crashes", "[clock]") {
  const auto name = uniqueClockName();
  const auto clock = FollowerClock(name);

  const auto pid = ::fork();
  REQUIRE(pid != -1);
  if (pid == 0) {
    auto broadcaster = ClockBroadcaster({ .name = name });
    broadcaster.post(TimePoint{});
    std::_Exit(EXIT_SUCCESS);  // without running destructors
  }
  auto status = -1;
  REQUIRE(::waitpid(pid, &status, 0) == pid);
  REQUIRE(status == 0);

  SECTION("while sleeping") {
    auto sleep = sleepAsync(clock, TimePoint{ 1h });
    REQUIRE_FALSE(isAsleep(sleep, WAKE_TIMEOUT));
    REQUIRE_FALSE(sleep.get());
  }
  SECTION("while waiting for the next tick") {
    REQUIRE(errorOf(clock.waitForNextTick(1ms)) == "Clock broadcaster stopped or crashed");
  }

  auto broadcaster = ClockBroadcaster({ .name = name });
  broadcaster.post(TimePoint{ 1h });
  REQUIRE(FollowerClock(name).sleepUntil(TimePoint{ 1h }));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Only one broadcaster can use a name", "[clock]") {
  const auto name = uniqueClockName();
  const auto broadcaster = ClockBroadcaster({ .name = name });
  REQUIRE_THROWS(ClockBroadcaster({ .name = name }));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Signals end waits", "[clock]") {
  const auto name = uniqueClockName();
  const auto broadcaster = ClockBroadcaster({ .name = name });
  const auto clock = FollowerClock(name);

  // std::signal sets SA_RESTART, with which the kernel resumes some system calls after a signal
  auto* const old_handler = std::signal(SIGUSR1, [](int /*signal*/) {});
  {
    // Signal repeatedly, as one that arrives before the wait begins has no effect
    const auto signaller = std::jthread([waiter = ::pthread_self()](const std::stop_token& st) {
      while (not st.stop_requested()) {
        std::this_thread::sleep_for(10ms);
        ::pthread_kill(waiter, SIGUSR1);
      }
    });
    CHECK(errorOf(clock.sleepFor(1h)) == "Interrupted by a signal");
    CHECK(errorOf(clock.waitForNextTick(1h)) == "Interrupted by a signal");
  }
  std::ignore = std::signal(SIGUSR1, old_handler);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
