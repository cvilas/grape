//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <atomic>
#include <chrono>
#include <stdexcept>
#include <thread>

#include "catch2/catch_test_macros.hpp"
#include "grape/realtime/thread.h"

namespace {

auto waitFor(const std::atomic_bool& flag) -> void {
  using namespace std::chrono_literals;
  const auto deadline = std::chrono::steady_clock::now() + 1s;
  while (not flag.load(std::memory_order_acquire)) {
    REQUIRE(std::chrono::steady_clock::now() < deadline);
    std::this_thread::yield();
  }
}

TEST_CASE("Stopping a thread interrupts its periodic wait", "[Thread]") {
  using namespace std::chrono_literals;
  static constexpr auto PROCESS_INTERVAL = 5s;
  static constexpr auto MAX_STOP_DURATION = 2s;
  auto process_started = std::atomic_bool{ false };
  auto config = grape::realtime::Thread::Config{};
  config.setup = [] { return true; };
  config.process = [&process_started] {
    process_started.store(true, std::memory_order_release);
    return true;
  };
  config.interval = PROCESS_INTERVAL;
  auto thread = grape::realtime::Thread{ std::move(config) };
  thread.start();
  while (not process_started.load(std::memory_order_acquire)) {
    std::this_thread::yield();
  }

  const auto start = std::chrono::steady_clock::now();
  thread.stop();
  const auto stop_duration = std::chrono::steady_clock::now() - start;

  REQUIRE(stop_duration < MAX_STOP_DURATION);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Thread invokes teardown exactly once after processing stops", "[Thread]") {
  auto process_started = std::atomic_bool{ false };
  auto teardown_count = std::atomic_int{ 0 };
  auto config = grape::realtime::Thread::Config{};
  config.setup = [] { return true; };
  config.process = [&process_started] {
    process_started.store(true, std::memory_order_release);
    return false;
  };
  config.teardown = [&teardown_count] { teardown_count.fetch_add(1, std::memory_order_relaxed); };

  auto thread = grape::realtime::Thread{ std::move(config) };
  thread.start();
  waitFor(process_started);
  thread.stop();

  REQUIRE(teardown_count == 1);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Thread skips processing and teardown when setup fails", "[Thread]") {
  auto process_count = std::atomic_int{ 0 };
  auto teardown_count = std::atomic_int{ 0 };
  auto config = grape::realtime::Thread::Config{};
  config.setup = [] { return false; };
  config.process = [&process_count] {
    process_count.fetch_add(1, std::memory_order_relaxed);
    return true;
  };
  config.teardown = [&teardown_count] { teardown_count.fetch_add(1, std::memory_order_relaxed); };

  auto thread = grape::realtime::Thread{ std::move(config) };
  thread.start();
  thread.stop();

  REQUIRE(process_count == 0);
  REQUIRE(teardown_count == 0);
}

#if not defined(__clang__) || not __has_feature(realtime_sanitizer)
//-------------------------------------------------------------------------------------------------
TEST_CASE("Thread teardown runs after a processing exception", "[Thread]") {
  auto process_started = std::atomic_bool{ false };
  auto teardown_called = std::atomic_bool{ false };
  auto config = grape::realtime::Thread::Config{};
  config.setup = [] { return true; };
  config.process = [&process_started] -> bool {
    process_started.store(true, std::memory_order_release);
    throw std::runtime_error{ "process failed" };
  };
  config.teardown = [&teardown_called] { teardown_called.store(true, std::memory_order_release); };

  auto thread = grape::realtime::Thread{ std::move(config) };
  thread.start();
  waitFor(process_started);
  thread.stop();

  REQUIRE(teardown_called.load(std::memory_order_acquire));
}
#endif

}  // namespace
