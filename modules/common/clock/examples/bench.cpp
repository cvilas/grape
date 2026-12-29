//=================================================================================================
// Copyright (C) 2025 GRAPE Contributors
//=================================================================================================

#include <atomic>
#include <chrono>
#include <thread>
#include <tuple>

#include <benchmark/benchmark.h>

#include "grape/clock/clock_broadcaster.h"
#include "grape/clock/follower_clock.h"
#include "grape/wall_clock.h"

namespace {

//-------------------------------------------------------------------------------------------------
void bmClockBroadcasterPost(benchmark::State& state) {
  const auto* const clock_name = "bm_clock_broadcaster";

  auto broadcaster = grape::clock::ClockBroadcaster({ .name = clock_name });
  auto tp = grape::clock::FollowerClock::TimePoint{};

  for (const auto unused : state) {
    (void)unused;
    broadcaster.post(tp);
    benchmark::DoNotOptimize(tp);
  }
  state.SetItemsProcessed(state.iterations());
}

BENCHMARK(bmClockBroadcasterPost)->Unit(benchmark::kNanosecond);

//-------------------------------------------------------------------------------------------------
// Cost of post() while a follower sleeps until a time later than any tick posted
void bmClockBroadcasterPostWithSleeper(benchmark::State& state) {
  using grape::clock::FollowerClock;
  const auto* const clock_name = "bm_clock_broadcaster_sleeper";

  auto broadcaster = grape::clock::ClockBroadcaster({ .name = clock_name });
  auto tp = FollowerClock::TimePoint{};
  broadcaster.post(tp);

  static constexpr auto WAKE_TIME = FollowerClock::TimePoint{ std::chrono::hours(24) };
  const auto sleeper =
      std::jthread([clock_name] { std::ignore = FollowerClock(clock_name).sleepUntil(WAKE_TIME); });
  static constexpr auto FALL_ASLEEP_TIME = std::chrono::milliseconds(10);
  std::this_thread::sleep_for(FALL_ASLEEP_TIME);

  for (const auto unused : state) {
    (void)unused;
    tp += std::chrono::nanoseconds(1);
    broadcaster.post(tp);
  }
  state.SetItemsProcessed(state.iterations());
  broadcaster.post(WAKE_TIME);  // release the sleeper
}

BENCHMARK(bmClockBroadcasterPostWithSleeper)->Unit(benchmark::kNanosecond);

//-------------------------------------------------------------------------------------------------
// CPU used by a follower sleeping for 100 ms of follower time, while ticks arrive at the rate given
// in Hz. The CPU column is the follower's.
void bmFollowerClockSleepFor(benchmark::State& state) {
  using grape::clock::FollowerClock;
  const auto* const clock_name = "bm_clock_sleep";
  const auto period = std::chrono::nanoseconds(std::chrono::seconds(1)) / state.range(0);

  auto broadcaster = grape::clock::ClockBroadcaster({ .name = clock_name });
  const auto ticker = std::jthread([&broadcaster, period](const std::stop_token& st) {
    auto tp = FollowerClock::TimePoint{};
    auto next = std::chrono::steady_clock::now();
    while (not st.stop_requested()) {
      next += period;
      std::this_thread::sleep_until(next);
      tp += period;
      broadcaster.post(tp);
    }
  });

  const auto clock = FollowerClock(clock_name);
  static constexpr auto FIRST_TICK_TIMEOUT = std::chrono::seconds(1);
  if (not clock.waitForNextTick(FIRST_TICK_TIMEOUT)) {
    state.SkipWithError("no tick");
    return;
  }
  static constexpr auto SLEEP_DURATION = std::chrono::milliseconds(100);
  for (const auto unused : state) {
    (void)unused;
    if (not clock.sleepFor(SLEEP_DURATION)) {
      state.SkipWithError("broadcaster stopped");
      return;
    }
  }
}

BENCHMARK(bmFollowerClockSleepFor)
    ->Arg(1'000)
    ->Arg(10'000)
    ->Arg(100'000)
    ->Iterations(10)
    ->UseRealTime()
    ->Unit(benchmark::kMillisecond);

//-------------------------------------------------------------------------------------------------
void bmFollowerClockNow(benchmark::State& state) {
  const auto* const clock_name = "bm_clock";

  const auto broadcaster = grape::clock::ClockBroadcaster({ .name = clock_name });  // owns the shm
  const auto clock = grape::clock::FollowerClock(clock_name);

  for (const auto unused : state) {
    (void)unused;
    auto time_point = clock.now();
    benchmark::DoNotOptimize(time_point);
  }
  state.SetItemsProcessed(state.iterations());
}

BENCHMARK(bmFollowerClockNow)->Unit(benchmark::kNanosecond);

//-------------------------------------------------------------------------------------------------
void bmWallClockNow(benchmark::State& state) {
  for (const auto unused : state) {
    (void)unused;
    auto wall_time = grape::WallClock::now();
    benchmark::DoNotOptimize(wall_time);
  }
  state.SetItemsProcessed(state.iterations());
}

BENCHMARK(bmWallClockNow)->Unit(benchmark::kNanosecond);

}  // namespace

BENCHMARK_MAIN();
