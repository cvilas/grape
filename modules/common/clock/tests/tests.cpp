//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <vector>

#include <pthread.h>

#include "catch2/catch_test_macros.hpp"
#include "grape/clock/clock_broadcaster.h"
#include "grape/clock/follower_clock.h"
#include "grape/exception.h"
#include "grape/shared_memory.h"
#include "grape/wall_clock.h"

namespace {

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

//-------------------------------------------------------------------------------------------------
TEST_CASE("Time conversion utilities", "[clock]") {
  SECTION("toNanos and fromNanos are inverse operations") {
    const auto nanos = 123456789LL;
    const auto tp = grape::clock::FollowerClock::fromNanos(nanos);
    REQUIRE(grape::clock::FollowerClock::toNanos(tp) == nanos);
  }

  SECTION("Zero nanoseconds maps to epoch") {
    const auto tp = grape::clock::FollowerClock::fromNanos(0);
    REQUIRE(grape::clock::FollowerClock::toNanos(tp) == 0);
  }

  SECTION("Negative nanoseconds are handled correctly") {
    const auto nanos = -123456789LL;
    const auto tp = grape::clock::FollowerClock::fromNanos(nanos);
    REQUIRE(grape::clock::FollowerClock::toNanos(tp) == nanos);
  }

  SECTION("Large nanosecond values are handled correctly") {
    const auto nanos = 9223372036854775LL;
    const auto tp = grape::clock::FollowerClock::fromNanos(nanos);
    REQUIRE(grape::clock::FollowerClock::toNanos(tp) == nanos);
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("FollowerClock time point arithmetic", "[clock]") {
  SECTION("Time point addition with duration") {
    const auto tp1 = grape::clock::FollowerClock::fromNanos(1000000000LL);
    const auto duration = std::chrono::milliseconds(500);
    const auto tp2 = tp1 + duration;

    const auto expected_nanos = 1000000000LL + 500000000LL;
    REQUIRE(grape::clock::FollowerClock::toNanos(tp2) == expected_nanos);
  }

  SECTION("Duration between time points") {
    const auto tp1 = grape::clock::FollowerClock::fromNanos(1000000000LL);
    const auto tp2 = grape::clock::FollowerClock::fromNanos(2000000000LL);
    const auto duration = tp2 - tp1;

    const auto expected_nanos = 1000000000LL;
    REQUIRE(std::chrono::duration_cast<std::chrono::nanoseconds>(duration).count() ==
            expected_nanos);
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("FollowerClock clock properties", "[clock]") {
  REQUIRE_FALSE(grape::clock::FollowerClock::IS_STEADY);

  using Duration = grape::clock::FollowerClock::Duration;
  using TimePoint = grape::clock::FollowerClock::TimePoint;

  static_assert(std::is_same_v<Duration::period, std::nano>);
  static_assert(std::is_same_v<Duration::rep, std::int64_t>);

  static_assert(std::is_same_v<TimePoint::clock, grape::clock::FollowerClock>);
  static_assert(std::is_same_v<TimePoint::duration, Duration>);
}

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

  // now() advances after sleepFor
  const auto tp1 = clock.now();
  clock.sleepFor(TICK_PERIOD);
  const auto tp2 = clock.now();
  REQUIRE(tp2 > tp1);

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

//-------------------------------------------------------------------------------------------------
auto uniqueClockName(std::string_view test) -> std::string {
  return std::format("test_clock_{}_{}", test, grape::WallClock::now().time_since_epoch().count());
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Next tick is detected when ticks differ by a multiple of 2^32 ns", "[clock]") {
  using namespace std::chrono_literals;
  using grape::clock::FollowerClock;
  const auto name = uniqueClockName("wrap");
  auto broadcaster = grape::clock::ClockBroadcaster({ .name = name });
  const auto clock = FollowerClock(name);
  broadcaster.post(FollowerClock::fromNanos(0));

  // Every tick has the same lower 32 bits, so a futex on those bits would never see a change
  static constexpr auto WAIT_TIMEOUT = 5s;
  auto ticked = std::atomic_bool{ false };
  auto done = std::atomic_bool{ false };
  const auto start = std::chrono::steady_clock::now();
  auto waiter = std::jthread([&] {
    ticked = clock.waitForNextTick(WAIT_TIMEOUT);
    done = true;
  });
  static constexpr auto TWO_POW_32 = 4'294'967'296LL;
  for (auto i = 1LL; not done; ++i) {
    std::this_thread::sleep_for(10ms);
    broadcaster.post(FollowerClock::fromNanos(i * TWO_POW_32));
  }
  waiter.join();
  REQUIRE(ticked);
  REQUIRE(std::chrono::steady_clock::now() - start < WAIT_TIMEOUT);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Waiting for the next tick times out if none arrives", "[clock]") {
  using namespace std::chrono_literals;
  const auto name = uniqueClockName("timeout");
  const auto broadcaster = grape::clock::ClockBroadcaster({ .name = name });
  const auto clock = grape::clock::FollowerClock(name);
  REQUIRE_FALSE(clock.waitForNextTick(50ms));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Followers sleeping until different times each wake at their own time", "[clock]") {
  // Followers holding a deadline slot are woken only by the tick that reaches their deadline;
  // otherwise they look again only when the stall timer expires, after 500 ms. So each must wake
  // well within that of its tick, or the deadline wakes are not working and stall polling is
  // rescuing it. Each must also sleep on until its tick is posted, however many come first.
  using namespace std::chrono_literals;
  using grape::clock::FollowerClock;
  using SteadyTime = std::chrono::steady_clock::time_point;
  static constexpr auto NUM_FOLLOWERS = 40UZ;  // more than the deadline slots in shared memory
  static constexpr auto TICK = std::chrono::milliseconds(1);
  static constexpr auto MAX_WAKE_LATENCY = 250ms;  // half the stall timeout
  static constexpr auto TEST_TIMEOUT = 10s;
  const auto name = uniqueClockName("deadlines");
  auto broadcaster = grape::clock::ClockBroadcaster({ .name = name });

  // follower i sleeps until (i + 1) ticks, and records the clock time and the steady time it woke
  auto woke_at = std::vector<std::int64_t>(NUM_FOLLOWERS, -1);
  auto woke_when = std::vector<SteadyTime>(NUM_FOLLOWERS);
  auto num_started = std::atomic_size_t{ 0 };
  auto num_woken = std::atomic_size_t{ 0 };
  auto followers = std::vector<std::jthread>{};
  for (auto i = 0UZ; i < NUM_FOLLOWERS; ++i) {
    followers.emplace_back([&, i] {
      const auto clock = FollowerClock(name);
      ++num_started;
      clock.sleepUntil(FollowerClock::TimePoint{ TICK * (i + 1) });
      woke_when.at(i) = std::chrono::steady_clock::now();
      woke_at.at(i) = FollowerClock::toNanos(clock.now());
      ++num_woken;
    });
  }

  // let every follower go to sleep, then advance time one tick per millisecond until all wake
  const auto give_up = std::chrono::steady_clock::now() + TEST_TIMEOUT;
  while ((num_started < NUM_FOLLOWERS) and (std::chrono::steady_clock::now() < give_up)) {
    std::this_thread::sleep_for(1ms);
  }
  REQUIRE(num_started == NUM_FOLLOWERS);
  std::this_thread::sleep_for(100ms);  // from starting to sleeping takes microseconds
  REQUIRE(num_woken == 0);

  auto posted_when = std::vector<SteadyTime>{};  // tick k reaches follower k's deadline
  auto now = FollowerClock::TimePoint{};
  while ((num_woken < NUM_FOLLOWERS) and (std::chrono::steady_clock::now() < give_up)) {
    now += TICK;
    posted_when.push_back(std::chrono::steady_clock::now());
    broadcaster.post(now);
    std::this_thread::sleep_for(1ms);
  }
  REQUIRE(num_woken == NUM_FOLLOWERS);
  followers.clear();
  REQUIRE(posted_when.size() >= NUM_FOLLOWERS);
  for (auto i = 0UZ; i < NUM_FOLLOWERS; ++i) {
    CAPTURE(i);
    REQUIRE(woke_at.at(i) >= FollowerClock::toNanos(FollowerClock::TimePoint{ TICK * (i + 1) }));
    REQUIRE(woke_when.at(i) >= posted_when.at(i));
    REQUIRE(woke_when.at(i) - posted_when.at(i) < MAX_WAKE_LATENCY);
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Sleeping ends when the broadcaster stops ticking", "[clock]") {
  using namespace std::chrono_literals;
  using grape::clock::FollowerClock;
  const auto name = uniqueClockName("stall");
  auto broadcaster = grape::clock::ClockBroadcaster({ .name = name });
  const auto clock = FollowerClock(name);
  broadcaster.post(FollowerClock::fromNanos(0));

  const auto start = std::chrono::steady_clock::now();
  clock.sleepFor(1h);
  const auto elapsed = std::chrono::steady_clock::now() - start;
  REQUIRE(elapsed >= 400ms);  // gives up after 500 ms without a tick
  REQUIRE(elapsed < 5s);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Signals do not keep a sleeper waiting after ticking stops", "[clock]") {
  using namespace std::chrono_literals;
  using grape::clock::FollowerClock;
  const auto name = uniqueClockName("signal");
  auto broadcaster = grape::clock::ClockBroadcaster({ .name = name });
  const auto clock = FollowerClock(name);
  broadcaster.post(FollowerClock::fromNanos(0));

  // a handled signal interrupts the futex wait
  auto* const old_handler = std::signal(SIGUSR1, [](int /*signal*/) {});
  REQUIRE(old_handler != SIG_ERR);

  // interrupt the sleeper more often than its 500 ms stall timeout
  auto done = std::atomic_bool{ false };
  auto sleeper = std::jthread([&] {
    clock.sleepFor(1h);
    done = true;
  });
  const auto give_up = std::chrono::steady_clock::now() + 5s;
  while ((not done) and (std::chrono::steady_clock::now() < give_up)) {
    std::this_thread::sleep_for(50ms);
    ::pthread_kill(sleeper.native_handle(), SIGUSR1);
  }
  const auto woke_while_signalled = done.load();
  sleeper.join();
  std::ignore = std::signal(SIGUSR1, old_handler);
  REQUIRE(woke_while_signalled);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Shared memory of another size is rejected as incompatible", "[clock]") {
  const auto name = uniqueClockName("size");
  const auto shm_name = std::format("/{}_tick", name);
  const auto shm = grape::SharedMemory::create(shm_name, sizeof(std::int64_t),
                                               grape::SharedMemory::Access::ReadWrite);
  REQUIRE(shm.has_value());
  CHECK_THROWS(grape::clock::FollowerClock(name));
  std::ignore = grape::SharedMemory::remove(shm_name);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
