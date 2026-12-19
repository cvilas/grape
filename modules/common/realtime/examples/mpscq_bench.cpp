//=================================================================================================
// Copyright (C) 2018 GRAPE Contributors
//=================================================================================================

// Throughput of MPSCQueue at each end, with the producer and the consumer on different threads.
// The thread at the other end runs as fast as it can, so the end being timed is the bottleneck.

#include <array>
#include <stop_token>
#include <thread>
#include <tuple>

#include <benchmark/benchmark.h>

#include "grape/realtime/mpsc_queue.h"

namespace {

struct Item {
  static constexpr auto DATA_SIZE = 1024U;
  std::array<std::byte, DATA_SIZE> data;
};

constexpr auto CAPACITY = 256U;

//-------------------------------------------------------------------------------------------------
// Items pushed per second, with a consumer popping on another thread
template <typename T>
void bmMpscqPush(benchmark::State& state) {
  auto queue = grape::realtime::MPSCQueue<T>(CAPACITY);
  const auto consumer = std::jthread([&queue](const std::stop_token& stop) -> void {
    while (not stop.stop_requested()) {
      std::ignore = queue.tryPop();
    }
  });

  for (const auto st : state) {
    (void)st;
    while (not queue.tryPush(T{})) {
    }
  }
  state.SetItemsProcessed(state.iterations());
}

//-------------------------------------------------------------------------------------------------
// Items popped per second, with a producer pushing on another thread
template <typename T>
void bmMpscqPop(benchmark::State& state) {
  auto queue = grape::realtime::MPSCQueue<T>(CAPACITY);
  const auto producer = std::jthread([&queue](const std::stop_token& stop) -> void {
    while (not stop.stop_requested()) {
      std::ignore = queue.tryPush(T{});
    }
  });

  for (const auto st : state) {
    (void)st;
    auto item = queue.tryPop();
    while (not item.has_value()) {
      item = queue.tryPop();
    }
    benchmark::DoNotOptimize(item);
  }
  state.SetItemsProcessed(state.iterations());
}

BENCHMARK(bmMpscqPush<int>)->UseRealTime();
BENCHMARK(bmMpscqPush<Item>)->UseRealTime();
BENCHMARK(bmMpscqPop<int>)->UseRealTime();
BENCHMARK(bmMpscqPop<Item>)->UseRealTime();

}  // namespace

BENCHMARK_MAIN();
