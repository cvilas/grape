//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <algorithm>
#include <array>
#include <atomic>
#include <concepts>
#include <csignal>
#include <cstring>
#include <expected>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "catch2/catch_test_macros.hpp"
#include "catch2/generators/catch_generators.hpp"
#include "grape/realtime/spmcq.h"
#include "grape/utils/cpu.h"
#include "grape/wall_clock.h"

namespace {

using grape::spmcq::Config;
using grape::spmcq::Reader;
using grape::spmcq::Writer;
using Policy = Reader::Policy;
using Status = Reader::Status;

constexpr auto CONFIG = Config{ .frame_length = sizeof(std::uint64_t), .num_frames = 4U };

//-------------------------------------------------------------------------------------------------
auto uniqueName() -> std::string {
  return std::format("spmcq_test_{}", grape::WallClock::now().time_since_epoch().count());
}

//-------------------------------------------------------------------------------------------------
struct Ring {
  std::string name = uniqueName();
  Writer writer = Writer::create(name, CONFIG).value();
  Reader reader = Reader::connect(name).value();
};

//-------------------------------------------------------------------------------------------------
void write(Writer& writer, std::uint64_t value) {
  writer.visit([&value](std::span<std::byte> frame) -> bool {
    std::memcpy(frame.data(), &value, sizeof(value));
    return true;
  });
}

//-------------------------------------------------------------------------------------------------
/// @return the value read, or why there is none
auto read(Reader& reader, Policy policy = Policy::Next) -> std::expected<std::uint64_t, Status> {
  std::uint64_t value{};
  const auto status = reader.visit(
      [&value](std::span<const std::byte> frame) {
        std::memcpy(&value, frame.data(), sizeof(value));
        return true;
      },
      policy);
  if (status != Status::Ok) {
    return std::unexpected{ status };
  }
  return value;
}

//-------------------------------------------------------------------------------------------------
/// Kills a child process while it holds the writer that fn returns: no destructor runs
template <std::invocable F>
void crash(const F& fn) {
  const auto child = ::fork();
  REQUIRE(child >= 0);
  if (child == 0) {
    try {
      const Writer writer = fn();
      std::ignore = ::raise(SIGKILL);
    } catch (...) {
      ::_exit(1);
    }
  }
  auto status = 0;
  REQUIRE(::waitpid(child, &status, 0) == child);
  REQUIRE(WIFSIGNALED(status));
  REQUIRE(WTERMSIG(status) == SIGKILL);
}

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

//-------------------------------------------------------------------------------------------------
TEST_CASE("Invalid config returns error", "[spmcq]") {
  REQUIRE_FALSE(Writer::create(uniqueName(), { .frame_length = 0U, .num_frames = 2U }));
  REQUIRE_FALSE(Writer::create(uniqueName(), { .frame_length = 1U, .num_frames = 1U }));
  // The size of the ring overflows to zero
  REQUIRE_FALSE(
      Writer::create(uniqueName(), { .frame_length = 1UZ << 33U, .num_frames = 1UZ << 31U }));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Readers see the configuration and metadata", "[spmcq]") {
  const auto name = uniqueName();
  const auto metadata = GENERATE(std::vector<std::byte>{}, std::vector(5U, std::byte{ 7 }));
  const auto writer = Writer::create(name, { .frame_length = 16U, .num_frames = 7U }, metadata);
  REQUIRE(writer);
  const auto reader = Reader::connect(name).value();
  REQUIRE(reader.config().frame_length == 16U);
  REQUIRE(reader.config().num_frames == 7U);
  REQUIRE(std::ranges::equal(reader.metadata(), metadata));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Each reader reads all frames in order", "[spmcq]") {
  auto ring = Ring{};
  auto other_reader = Reader::connect(ring.name).value();
  for (auto* reader : { &ring.reader, &other_reader }) {
    REQUIRE(read(*reader) == std::unexpected{ Status::Empty });
  }
  for (auto value = 1U; value < CONFIG.num_frames; ++value) {
    write(ring.writer, value);
  }
  for (auto* reader : { &ring.reader, &other_reader }) {
    for (auto value = 1U; value < CONFIG.num_frames; ++value) {
      REQUIRE(read(*reader) == value);
    }
    REQUIRE(read(*reader) == std::unexpected{ Status::Empty });
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A reader that the writer laps drops frames and catches up", "[spmcq]") {
  auto ring = Ring{};
  for (auto value = 0U; value < CONFIG.num_frames; ++value) {
    write(ring.writer, value);
  }
  REQUIRE(read(ring.reader) == std::unexpected{ Status::Dropped });
  REQUIRE(read(ring.reader) == std::unexpected{ Status::Empty });
  write(ring.writer, 99U);
  REQUIRE(read(ring.reader) == 99U);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A frame overwritten while being read is dropped", "[spmcq]") {
  auto ring = Ring{};
  write(ring.writer, 0U);
  const auto status = ring.reader.visit([&ring](std::span<const std::byte>) {
    for (auto value = 1U; value < CONFIG.num_frames; ++value) {
      write(ring.writer, value);
    }
    return true;
  });
  REQUIRE(status == Status::Dropped);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Reading the latest frame skips older ones, and reads none twice", "[spmcq]") {
  auto ring = Ring{};
  REQUIRE(read(ring.reader, Policy::Latest) == std::unexpected{ Status::Empty });
  write(ring.writer, 1U);
  write(ring.writer, 2U);
  REQUIRE(read(ring.reader, Policy::Latest) == 2U);
  REQUIRE(read(ring.reader, Policy::Latest) == std::unexpected{ Status::Empty });
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Aborted writes and reads do not advance", "[spmcq]") {
  auto ring = Ring{};
  ring.writer.visit([](std::span<std::byte>) { return false; });
  REQUIRE(read(ring.reader) == std::unexpected{ Status::Empty });

  write(ring.writer, 1U);
  REQUIRE(ring.reader.visit([](std::span<const std::byte>) { return false; }) == Status::Canceled);
  REQUIRE(read(ring.reader) == 1U);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Only one writer allowed at a time", "[spmcq]") {
  auto ring = Ring{};
  REQUIRE_FALSE(Writer::create(ring.name, CONFIG));
  REQUIRE_FALSE(Writer::create(ring.name, { .frame_length = 16U, .num_frames = 4U }));
  REQUIRE(read(ring.reader) == std::unexpected{ Status::Empty });  // not retired
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Readers finish the ring of a writer that exited, then reconnect", "[spmcq]") {
  const auto policy = GENERATE(Policy::Next, Policy::Latest);
  const auto name = uniqueName();
  auto writer = std::optional{ Writer::create(name, CONFIG).value() };
  auto reader = Reader::connect(name).value();
  REQUIRE(reader.hasWriter());
  write(*writer, 1U);

  writer.reset();
  REQUIRE_FALSE(reader.hasWriter());
  REQUIRE_FALSE(Reader::connect(name));
  REQUIRE(read(reader, policy) == 1U);
  REQUIRE(read(reader, policy) == std::unexpected{ Status::Retired });

  // The next writer may use another configuration. Nothing it wrote is missed
  auto next_writer = Writer::create(name, { .frame_length = 16U, .num_frames = 4U }).value();
  write(next_writer, 2U);
  write(next_writer, 3U);
  auto next_reader = Reader::connect(name).value();
  REQUIRE(read(next_reader) == 2U);
  REQUIRE(read(next_reader) == 3U);
  REQUIRE(read(reader, policy) == std::unexpected{ Status::Retired });
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("The ring of a writer that crashed is replaced", "[spmcq]") {
  const auto name = uniqueName();
  crash([&name] {
    auto writer = Writer::create(name, CONFIG).value();
    write(writer, 1U);
    return writer;
  });
  auto reader = Reader::connect(name).value();
  REQUIRE_FALSE(reader.hasWriter());
  REQUIRE(read(reader) == 1U);
  REQUIRE(read(reader) == std::unexpected{ Status::Empty });

  auto writer = Writer::create(name, CONFIG).value();
  REQUIRE(read(reader) == std::unexpected{ Status::Retired });
  write(writer, 2U);
  auto next_reader = Reader::connect(name).value();
  REQUIRE(read(next_reader) == 2U);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A frame being written when its writer crashes is never read", "[spmcq]") {
  const auto name = uniqueName();
  crash([&name] {
    auto writer = Writer::create(name, CONFIG).value();
    for (auto value = 0U; value < CONFIG.num_frames; ++value) {
      write(writer, value);
    }
    // Overwrite half of the oldest frame, the one a reader reads next, and die
    writer.visit([](std::span<std::byte> frame) -> bool {
      std::ranges::fill(frame.first(frame.size() / 2), std::byte{ 0xFF });
      return ::raise(SIGKILL) == 0;
    });
    return writer;
  });
  auto reader = Reader::connect(name).value();
  REQUIRE(read(reader) == std::unexpected{ Status::Dropped });
  REQUIRE(read(reader) == std::unexpected{ Status::Empty });
  REQUIRE(Writer::create(name, CONFIG));  // cleans up
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A ring whose creator died before it was ready is taken over", "[spmcq]") {
  // Killed before sizing the shared memory, or before marking the ring ready, whether the next
  // writer needs the same size or another
  static constexpr auto SAME_SIZE =
      grape::CACHE_LINE_SIZE + (CONFIG.frame_length * CONFIG.num_frames);
  const auto size = GENERATE(0UZ, SAME_SIZE, 4096UZ);
  const auto name = uniqueName();
  const auto fd =
      ::shm_open(std::format("/{}_spmcq", name).c_str(), O_CREAT | O_RDWR, S_IRUSR | S_IWUSR);
  REQUIRE(fd >= 0);
  REQUIRE(::ftruncate(fd, static_cast<off_t>(size)) == 0);
  ::close(fd);
  REQUIRE_FALSE(Reader::connect(name));

  auto writer = Writer::create(name, CONFIG).value();
  write(writer, 1U);
  auto reader = Reader::connect(name).value();
  REQUIRE(read(reader) == 1U);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Racing writers never leave two writers", "[spmcq]") {
  // Threads create and remove one ring as fast as they can. At most one writer may be alive, and
  // the name must refer to its ring. Locks are per open file description, so threads contend as
  // processes would.
  static constexpr auto NUM_THREADS = 8U;
  static constexpr auto ITERATIONS = 400U;
  const auto name = uniqueName();
  auto live = std::atomic_int{ 0 };
  auto two_writers = std::atomic_int{ 0 };
  auto lost_name = std::atomic_int{ 0 };
  auto created = std::atomic_uint{ 0 };
  auto threads = std::vector<std::jthread>{};
  for (auto thread = 0U; thread < NUM_THREADS; ++thread) {
    threads.emplace_back([&, thread] {
      const auto config =
          Config{ .frame_length = (thread % 2U == 0U) ? 8U : 16U, .num_frames = 4U };
      for (auto i = 0U; i < ITERATIONS; ++i) {
        auto writer = Writer::create(name, config);
        if (not writer) {
          continue;  // another writer holds it
        }
        created.fetch_add(1U);
        two_writers.fetch_add(live.fetch_add(1));
        const auto token = (thread * ITERATIONS) + i;
        write(*writer, token);
        auto reader = Reader::connect(name);
        if (not reader or (read(*reader) != token)) {
          lost_name.fetch_add(1);
        }
        live.fetch_sub(1);  // before the writer goes, at the end of the scope
      }
    });
  }
  threads.clear();
  CHECK(created.load() > NUM_THREADS);
  CHECK(two_writers.load() == 0);
  CHECK(lost_name.load() == 0);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Concurrent writer and reader", "[spmcq]") {
  static constexpr auto NUM_WRITES = 1000U;
  const auto name = uniqueName();
  // Large enough that the writer never laps the reader
  auto writer = Writer::create(name, { .frame_length = 8U, .num_frames = NUM_WRITES + 1U }).value();
  auto reader = Reader::connect(name).value();
  const auto producer = std::jthread([&writer] {
    for (auto value = 0U; value < NUM_WRITES; ++value) {
      write(writer, value);
    }
  });
  for (auto expected = 0U; expected < NUM_WRITES;) {
    if (const auto value = read(reader); value != std::unexpected{ Status::Empty }) {
      REQUIRE(value == expected);
      ++expected;
    }
  }
}

//-------------------------------------------------------------------------------------------------
// Stress test for the post-read lap check: a tiny ring forces the writer to constantly overwrite
// frames being read. Each frame is filled with a single byte value, so a frame with mixed bytes is
// torn and must never be reported as Ok. Can only detect bugs, not prove their absence; most
// effective on weakly ordered CPUs (e.g. aarch64). Hidden from default runs; see README.
TEST_CASE("Readers never observe torn frames as Ok", "[spmcq][.stress]") {
  static constexpr auto FRAME_LENGTH = 4096UZ;
  static constexpr auto NUM_FRAMES = 2UZ;
  static constexpr auto NUM_WRITES = 2'000'000UZ;
  static constexpr auto NUM_READERS = 3UZ;

  const auto name = uniqueName();
  auto writer =
      Writer::create(name, { .frame_length = FRAME_LENGTH, .num_frames = NUM_FRAMES }).value();

  std::atomic<bool> done{ false };
  std::atomic<std::uint64_t> num_ok{ 0 };
  std::atomic<std::uint64_t> num_dropped{ 0 };
  std::atomic<std::uint64_t> num_torn{ 0 };

  std::vector<std::jthread> readers;
  readers.reserve(NUM_READERS);
  for (auto idx = 0UZ; idx < NUM_READERS; ++idx) {
    readers.emplace_back(
        [reader = Reader::connect(name).value(), &done, &num_ok, &num_dropped, &num_torn] mutable {
          auto snapshot = std::array<std::byte, FRAME_LENGTH>{};
          while (not done.load(std::memory_order_acquire)) {
            const auto status = reader.visit([&snapshot](std::span<const std::byte> frame) {
              std::ranges::copy(frame, snapshot.begin());
              return true;
            });
            if (status == Status::Ok) {
              num_ok.fetch_add(1, std::memory_order_relaxed);
              const auto first = snapshot.front();
              if (not std::ranges::all_of(snapshot, [first](auto byte) { return byte == first; })) {
                num_torn.fetch_add(1, std::memory_order_relaxed);
              }
            } else if (status == Status::Dropped) {
              num_dropped.fetch_add(1, std::memory_order_relaxed);
            }
          }
        });
  }

  for (auto i = 0UZ; i < NUM_WRITES; ++i) {
    writer.visit([i](std::span<std::byte> frame) {
      std::ranges::fill(frame, static_cast<std::byte>(i & 0xFFU));
      return true;
    });
  }
  done.store(true, std::memory_order_release);
  readers.clear();

  CHECK(num_ok.load() > 0);
  CHECK(num_dropped.load() > 0);
  REQUIRE(num_torn.load() == 0);
}
// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
