//=================================================================================================
// Copyright (C) 2018 GRAPE Contributors
//=================================================================================================

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

#include "catch2/catch_test_macros.hpp"
#include "grape/realtime/mpsc_queue.h"

namespace {

//-------------------------------------------------------------------------------------------------
TEST_CASE("Baseline single producer and single consumer case", "[mpsc_queue]") {
  static constexpr std::size_t CAPACITY = 3;
  grape::realtime::MPSCQueue<int> queue(CAPACITY);

  REQUIRE(queue.tryPush(1));
  REQUIRE(queue.tryPush(2));
  REQUIRE(queue.tryPush(3));

  REQUIRE(queue.count() == 3U);

  REQUIRE(queue.tryPop() == 1);
  REQUIRE(queue.tryPop() == 2);
  REQUIRE(queue.tryPop() == 3);

  REQUIRE(queue.count() == 0U);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Multiple producers should be able to push", "[mpsc_queue]") {
  static constexpr std::size_t CAPACITY = 100;
  grape::realtime::MPSCQueue<int> queue(CAPACITY);

  static constexpr std::size_t NUM_PRODUCERS = 5;
  static constexpr std::size_t NUM_ITEMS_PER_PRODUCER = 10;

  std::vector<std::thread> producers;
  producers.reserve(NUM_PRODUCERS);
  for (std::size_t i = 0; i < NUM_PRODUCERS; ++i) {
    producers.emplace_back([&queue, i] -> void {
      for (std::size_t j = 0; j < NUM_ITEMS_PER_PRODUCER; ++j) {
        std::ignore = queue.tryPush(static_cast<int>((i * NUM_ITEMS_PER_PRODUCER) + j));
      }
    });
  }

  for (auto& producer : producers) {
    producer.join();
  }
  static constexpr auto EXPECTED_COUNT = NUM_PRODUCERS * NUM_ITEMS_PER_PRODUCER;
  REQUIRE(queue.count() == EXPECTED_COUNT);

  std::vector<int> popped_items;
  popped_items.reserve(EXPECTED_COUNT);
  while (auto item = queue.tryPop()) {
    if (item.has_value()) {
      popped_items.push_back(item.value());
    }
  }

  REQUIRE(popped_items.size() == EXPECTED_COUNT);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Pushing into full queue should return false", "[mpsc_queue]") {
  static constexpr std::size_t CAPACITY = 2;
  grape::realtime::MPSCQueue<int> queue(CAPACITY);

  REQUIRE(queue.tryPush(1));
  REQUIRE(queue.tryPush(2));

  REQUIRE_FALSE(queue.tryPush(3));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Popping empty queue should return false", "[mpsc_queue]") {
  static constexpr std::size_t CAPACITY = 3;
  grape::realtime::MPSCQueue<int> queue(CAPACITY);

  REQUIRE_FALSE(queue.tryPop().has_value());
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Concurrent MPSC producers and consumer preserve every item", "[mpsc_queue]") {
  static constexpr auto NUM_PRODUCERS = 4UZ;
  static constexpr auto ITEMS_PER_PRODUCER = 2'000UZ;
  static constexpr auto NUM_ITEMS = NUM_PRODUCERS * ITEMS_PER_PRODUCER;
  static constexpr auto CAPACITY = 7UZ;
  static constexpr auto TIMEOUT = std::chrono::seconds{ 5 };
  grape::realtime::MPSCQueue<std::size_t> queue(CAPACITY);

  const auto deadline = std::chrono::steady_clock::now() + TIMEOUT;
  auto timed_out = std::atomic_bool{ false };
  auto producers_done = std::atomic_size_t{ 0 };
  auto workers = std::vector<std::jthread>{};
  workers.reserve(NUM_PRODUCERS);
  for (auto producer = 0UZ; producer < NUM_PRODUCERS; ++producer) {
    workers.emplace_back([&, producer] {
      for (auto item = 0UZ; item < ITEMS_PER_PRODUCER; ++item) {
        const auto value = (producer * ITEMS_PER_PRODUCER) + item;
        while (not queue.tryPush(std::size_t{ value })) {
          if (timed_out.load(std::memory_order_relaxed) ||
              (std::chrono::steady_clock::now() >= deadline)) {
            timed_out.store(true, std::memory_order_release);
            return;
          }
          std::this_thread::yield();
        }
      }
      producers_done.fetch_add(1, std::memory_order_release);
    });
  }

  auto seen = std::vector<bool>(NUM_ITEMS);
  auto count = 0UZ;
  auto valid = true;
  while ((count < NUM_ITEMS) || (producers_done.load(std::memory_order_acquire) != NUM_PRODUCERS)) {
    if (std::chrono::steady_clock::now() >= deadline) {
      timed_out.store(true, std::memory_order_release);
      break;
    }
    const auto item = queue.tryPop();
    if (not item) {
      std::this_thread::yield();
      continue;
    }
    ++count;
    if (*item >= NUM_ITEMS || seen.at(*item)) {
      valid = false;
      continue;
    }
    seen.at(*item) = true;
  }
  workers.clear();

  REQUIRE_FALSE(timed_out.load(std::memory_order_acquire));
  REQUIRE(count == NUM_ITEMS);
  REQUIRE(valid);
  REQUIRE(queue.count() == 0);
  REQUIRE(std::ranges::all_of(seen, [](const bool value) { return value; }));
}

}  // namespace
