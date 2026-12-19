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
TEST_CASE("Count should be zero on initialization", "[FIFOBuffer]") {
  constexpr grape::FIFOBuffer::Config CONFIG{ .frame_length = 64U, .num_frames = 10U };
  const auto buffer = grape::FIFOBuffer(CONFIG);
  REQUIRE(buffer.count() == 0);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Writes and reads are in FIFO order", "[FIFOBuffer]") {
  constexpr grape::FIFOBuffer::Config CONFIG{ .frame_length = 64U, .num_frames = 5U };
  grape::FIFOBuffer buffer(CONFIG);

  // write
  for (std::size_t i = 0; i < CONFIG.num_frames; ++i) {
    const auto test_data = std::vector<std::byte>(CONFIG.frame_length, static_cast<std::byte>(i));
    REQUIRE(buffer.visitToWrite([&test_data](std::span<std::byte> frame) -> void {
      std::ranges::copy(test_data, frame.begin());
    }));
    REQUIRE(buffer.count() == i + 1);
  }

  // read
  for (std::size_t i = 0; i < CONFIG.num_frames; ++i) {
    std::vector<std::byte> read_data(CONFIG.frame_length, static_cast<std::byte>(0xff));
    REQUIRE(buffer.visitToRead([&read_data](std::span<const std::byte> frame) -> void {
      std::ranges::copy(frame, read_data.begin());
    }));
    REQUIRE(buffer.count() == CONFIG.num_frames - i - 1);
    REQUIRE(std::vector<std::byte>(CONFIG.frame_length, static_cast<std::byte>(i)) == read_data);
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Attempt to write to a full buffer should fail", "[FIFOBuffer]") {
  constexpr grape::FIFOBuffer::Config CONFIG{ .frame_length = 64U, .num_frames = 5U };
  grape::FIFOBuffer buffer(CONFIG);
  for (std::size_t i = 0; i < CONFIG.num_frames; ++i) {
    REQUIRE(buffer.visitToWrite([&](std::span<std::byte>) -> void {
      // Writing to fill up the buffer
    }));
  }
  REQUIRE(buffer.count() == CONFIG.num_frames);
  REQUIRE_FALSE(buffer.visitToWrite([&](std::span<std::byte>) -> void {
    // Attempting to write to a full buffer
  }));
  REQUIRE(buffer.count() == CONFIG.num_frames);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Attempt to read from an empty buffer should fail", "[FIFOBuffer]") {
  constexpr grape::FIFOBuffer::Config CONFIG{ .frame_length = 64U, .num_frames = 5U };
  grape::FIFOBuffer buffer(CONFIG);
  REQUIRE_FALSE(buffer.visitToRead([&](std::span<const std::byte>) -> void {
    // Attempting to read from an empty buffer
  }));
  REQUIRE(buffer.count() == 0);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Construction without frames should throw", "[FIFOBuffer]") {
  REQUIRE_THROWS(grape::FIFOBuffer({ .frame_length = 64U, .num_frames = 0U }));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Frames are intact across many laps of the buffer", "[FIFOBuffer]") {
  constexpr grape::FIFOBuffer::Config CONFIG{ .frame_length = 100U, .num_frames = 3U };
  constexpr auto NUM_LAPS = 10UZ;
  grape::FIFOBuffer buffer(CONFIG);
  for (auto i = 0UZ; i < CONFIG.num_frames * NUM_LAPS; ++i) {
    const auto value = static_cast<std::byte>(i);
    REQUIRE(buffer.visitToWrite([value](std::span<std::byte> frame) -> void {
      REQUIRE(frame.size() == CONFIG.frame_length);
      std::ranges::fill(frame, value);
    }));
    REQUIRE(buffer.visitToRead([value](std::span<const std::byte> frame) -> void {
      REQUIRE(frame.size() == CONFIG.frame_length);
      REQUIRE(std::ranges::all_of(frame, [value](std::byte byte) { return byte == value; }));
    }));
  }
  REQUIRE(buffer.count() == 0);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Concurrent FIFO producers and consumer preserve every frame", "[FIFOBuffer]") {
  static constexpr auto NUM_PRODUCERS = 4UZ;
  static constexpr auto ITEMS_PER_PRODUCER = 2'000UZ;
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
