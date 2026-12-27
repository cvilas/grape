//=================================================================================================
// Copyright (C) 2018 GRAPE Contributors
//=================================================================================================

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <thread>
#include <vector>

#include "catch2/catch_test_macros.hpp"
#include "grape/fifo_buffer.h"

namespace {

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

//-------------------------------------------------------------------------------------------------
TEST_CASE("Frames are read in FIFO order and intact across laps of the buffer", "[FIFOBuffer]") {
  constexpr grape::FIFOBuffer::Config CONFIG{ .frame_length = 64U, .num_frames = 3U };
  constexpr auto NUM_LAPS = 3UZ;
  grape::FIFOBuffer buffer(CONFIG);
  const auto write = [&buffer](std::byte value) -> bool {
    return buffer.visitToWrite(
        [value](std::span<std::byte> frame) -> void { std::ranges::fill(frame, value); });
  };
  const auto read_matches = [&buffer](std::byte value) -> bool {
    auto matches = false;
    return buffer.visitToRead([value, &matches](std::span<const std::byte> frame) -> void {
      matches = (frame.size() == CONFIG.frame_length) and
                std::ranges::all_of(frame, [value](std::byte byte) { return byte == value; });
    }) and matches;
  };

  // empty: reads fail
  REQUIRE(buffer.count() == 0);
  REQUIRE_FALSE(buffer.visitToRead([](std::span<const std::byte>) -> void {}));

  auto next_write = 0UZ;
  auto next_read = 0UZ;
  for (auto lap = 0UZ; lap < NUM_LAPS; ++lap) {
    for (auto i = 0UZ; i < CONFIG.num_frames; ++i) {
      REQUIRE(write(static_cast<std::byte>(next_write++)));
      REQUIRE(buffer.count() == i + 1);
    }
    // full: writes fail and leave contents untouched
    REQUIRE_FALSE(write(std::byte{ 0xff }));
    REQUIRE(buffer.count() == CONFIG.num_frames);
    for (auto i = 0UZ; i < CONFIG.num_frames; ++i) {
      REQUIRE(read_matches(static_cast<std::byte>(next_read++)));
      REQUIRE(buffer.count() == CONFIG.num_frames - i - 1);
    }
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Construction without frames should throw", "[FIFOBuffer]") {
  REQUIRE_THROWS(grape::FIFOBuffer({ .frame_length = 64U, .num_frames = 0U }));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Concurrent FIFO producers and consumer preserve every frame", "[FIFOBuffer]") {
  static constexpr auto NUM_PRODUCERS = 4UZ;
  static constexpr auto ITEMS_PER_PRODUCER = 500UZ;
  static constexpr auto NUM_ITEMS = NUM_PRODUCERS * ITEMS_PER_PRODUCER;
  static constexpr auto TIMEOUT = std::chrono::seconds{ 5 };
  static constexpr auto CONFIG =
      grape::FIFOBuffer::Config{ .frame_length = sizeof(std::size_t), .num_frames = 7U };

  grape::FIFOBuffer buffer(CONFIG);
  const auto deadline = std::chrono::steady_clock::now() + TIMEOUT;
  auto timed_out = std::atomic_bool{ false };
  auto producers_done = std::atomic_size_t{ 0 };
  auto workers = std::vector<std::jthread>{};
  workers.reserve(NUM_PRODUCERS);
  for (auto producer = 0UZ; producer < NUM_PRODUCERS; ++producer) {
    workers.emplace_back([&, producer] {
      for (auto item = 0UZ; item < ITEMS_PER_PRODUCER; ++item) {
        const auto value = (producer * ITEMS_PER_PRODUCER) + item;
        while (not buffer.visitToWrite([value](std::span<std::byte> frame) {
          std::memcpy(frame.data(), &value, frame.size());
        })) {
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
    const auto read = buffer.visitToRead([&](std::span<const std::byte> frame) {
      std::size_t value{};
      std::memcpy(&value, frame.data(), frame.size());
      ++count;
      if (value >= NUM_ITEMS || seen.at(value)) {
        valid = false;
        return;
      }
      seen.at(value) = true;
    });
    if (not read) {
      std::this_thread::yield();
    }
  }
  workers.clear();

  REQUIRE_FALSE(timed_out.load(std::memory_order_acquire));
  REQUIRE(count == NUM_ITEMS);
  REQUIRE(valid);
  REQUIRE(buffer.count() == 0);
  REQUIRE(std::ranges::all_of(seen, [](const bool value) { return value; }));
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
