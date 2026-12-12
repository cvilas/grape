//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <atomic>
#include <chrono>
#include <thread>

#include "catch2/catch_test_macros.hpp"
#include "grape/realtime/thread.h"

namespace {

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

}  // namespace
