//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <algorithm>
#include <array>
#include <atomic>
#include <csignal>
#include <cstring>
#include <expected>
#include <format>
#include <span>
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
#include "grape/realtime/spmcq.h"
#include "grape/utils/scope_guard.h"
#include "grape/wall_clock.h"

namespace {

using grape::spmcq::Config;
using grape::spmcq::Reader;
using grape::spmcq::Writer;

//-------------------------------------------------------------------------------------------------
auto uniqueName() -> std::string {
  return std::format("spmcq_test_{}", grape::WallClock::now().time_since_epoch().count());
}

//-------------------------------------------------------------------------------------------------
/// A unique ring name. Rings outlive their writers, so the ring is removed when this goes out of
/// scope; declare it before the writers that use it.
struct TestRing {
  std::string name = uniqueName();
  TestRing() = default;
  ~TestRing() {
    std::ignore = Writer::remove(name);
  }
  TestRing(const TestRing&) = delete;
  TestRing(TestRing&&) = delete;
  auto operator=(const TestRing&) -> TestRing& = delete;
  auto operator=(TestRing&&) -> TestRing& = delete;
};

//-------------------------------------------------------------------------------------------------
// Helpers to write/read a uint64_t value via the visitor interface.
void writeValue(Writer& writer, std::uint64_t value) {
  writer.visit([&value](std::span<std::byte> frame) -> bool {
    std::memcpy(frame.data(), &value, sizeof(value));
    return true;
  });
}

auto readValue(Reader& reader, Reader::Policy policy) -> std::pair<Reader::Status, std::uint64_t> {
  std::uint64_t value{};
  const auto status = reader.visit(
      [&value](std::span<const std::byte> frame) {
        std::memcpy(&value, frame.data(), sizeof(value));
        return true;
      },
      policy);
  return { status, value };
}

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

//-------------------------------------------------------------------------------------------------
TEST_CASE("Invalid config returns error", "[spmcq]") {
  REQUIRE_FALSE(Writer::create(uniqueName(), Config{ .frame_length = 0U, .num_frames = 1U }));
  REQUIRE_FALSE(Writer::create(uniqueName(), Config{ .frame_length = 1U, .num_frames = 0U }));
  REQUIRE_FALSE(Writer::create(uniqueName(), Config{ .frame_length = 0U, .num_frames = 0U }));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Read from empty buffer returns Empty", "[spmcq]") {
  const auto ring = TestRing{};
  const auto& name = ring.name;
  auto maybe_writer = Writer::create(name, Config{ .frame_length = 8U, .num_frames = 4U });
  REQUIRE(maybe_writer);
  auto maybe_reader = Reader::connect(name);
  REQUIRE(maybe_reader);
  auto& reader = maybe_reader.value();

  const auto [status, unused] = readValue(reader, Reader::Policy::Next);
  REQUIRE(status == Reader::Status::Empty);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Single write and read round-trips data", "[spmcq]") {
  const auto ring = TestRing{};
  const auto& name = ring.name;
  auto maybe_writer = Writer::create(name, Config{ .frame_length = 8U, .num_frames = 4U });
  REQUIRE(maybe_writer);
  auto& writer = maybe_writer.value();
  auto maybe_reader = Reader::connect(name);
  REQUIRE(maybe_reader);
  auto& reader = maybe_reader.value();

  static constexpr auto EXPECTED = std::uint64_t{ 0xDEADBEEF };
  writeValue(writer, EXPECTED);
  const auto [status, value] = readValue(reader, Reader::Policy::Next);
  REQUIRE(status == Reader::Status::Ok);
  REQUIRE(value == EXPECTED);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Reads are in FIFO order", "[spmcq]") {
  static constexpr auto NUM_FRAMES = 8UZ;
  const auto ring = TestRing{};
  const auto& name = ring.name;
  auto maybe_writer = Writer::create(name, Config{ .frame_length = 8U, .num_frames = NUM_FRAMES });
  REQUIRE(maybe_writer);
  auto& writer = maybe_writer.value();
  auto maybe_reader = Reader::connect(name);
  REQUIRE(maybe_reader);
  auto& reader = maybe_reader.value();

  for (std::uint64_t i = 0; i < NUM_FRAMES - 1; ++i) {
    writeValue(writer, i);
  }

  for (std::uint64_t i = 0; i < NUM_FRAMES - 1; ++i) {
    const auto [status, value] = readValue(reader, Reader::Policy::Next);
    REQUIRE(status == Reader::Status::Ok);
    REQUIRE(value == i);
  }

  // Buffer is now drained
  const auto [status, unused] = readValue(reader, Reader::Policy::Next);
  REQUIRE(status == Reader::Status::Empty);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Write to full buffer never fails (ring semantics)", "[spmcq]") {
  static constexpr auto CAPACITY = 4UZ;
  const auto ring = TestRing{};
  const auto& name = ring.name;
  auto maybe_writer = Writer::create(name, Config{ .frame_length = 8U, .num_frames = CAPACITY });
  REQUIRE(maybe_writer);
  auto& writer = maybe_writer.value();

  // Writing more than capacity must always succeed; writer laps silently.
  for (std::uint64_t i = 0; i < CAPACITY * 3; ++i) {
    REQUIRE_NOTHROW(writeValue(writer, i));
  }
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Writer lapping reader returns Dropped", "[spmcq]") {
  static constexpr auto CAPACITY = 4UZ;
  const auto ring = TestRing{};
  const auto& name = ring.name;
  auto maybe_writer = Writer::create(name, Config{ .frame_length = 8U, .num_frames = CAPACITY });
  REQUIRE(maybe_writer);
  auto& writer = maybe_writer.value();
  auto maybe_reader = Reader::connect(name);
  REQUIRE(maybe_reader);
  auto& reader = maybe_reader.value();

  // Fill past capacity so reader is fully lapped.
  for (std::uint64_t i = 0; i < CAPACITY + 1; ++i) {
    writeValue(writer, i);
  }

  const auto [status, unused] = readValue(reader, Reader::Policy::Next);
  REQUIRE(status == Reader::Status::Dropped);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("After Dropped, reader is at write_count and reports Empty", "[spmcq]") {
  static constexpr auto CAPACITY = 4UZ;
  const auto ring = TestRing{};
  const auto& name = ring.name;
  auto maybe_writer = Writer::create(name, Config{ .frame_length = 8U, .num_frames = CAPACITY });
  REQUIRE(maybe_writer);
  auto& writer = maybe_writer.value();
  auto maybe_reader = Reader::connect(name);
  REQUIRE(maybe_reader);
  auto& reader = maybe_reader.value();

  for (std::uint64_t i = 0; i < CAPACITY + 1; ++i) {
    writeValue(writer, i);
  }

  // Consume the Dropped status
  REQUIRE(readValue(reader, Reader::Policy::Next).first == Reader::Status::Dropped);
  // Reader is now at write_count; no further frames to read
  REQUIRE(readValue(reader, Reader::Policy::Next).first == Reader::Status::Empty);

  // New write is immediately readable
  static constexpr auto NEW_VALUE = std::uint64_t{ 99 };
  writeValue(writer, NEW_VALUE);
  const auto [status, value] = readValue(reader, Reader::Policy::Next);
  REQUIRE(status == Reader::Status::Ok);
  REQUIRE(value == NEW_VALUE);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Only one writer allowed at a time", "[spmcq]") {
  const auto ring = TestRing{};
  const auto& name = ring.name;
  auto maybe_writer = Writer::create(name, Config{ .frame_length = 8U, .num_frames = 4U });
  REQUIRE(maybe_writer);

  // Second writer with the same name must fail.
  const auto maybe_dup = Writer::create(name, Config{ .frame_length = 8U, .num_frames = 4U });
  REQUIRE_FALSE(maybe_dup);

  // Even with another configuration: it may not replace a live writer's ring
  REQUIRE_FALSE(Writer::create(name, Config{ .frame_length = 16U, .num_frames = 4U }));
  const auto reader = Reader::connect(name);
  REQUIRE(reader);
  REQUIRE_FALSE(reader->isRetired());
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Connect to non-existent buffer returns error", "[spmcq]") {
  static constexpr auto UNKNOWN = "no_such_spmcq_buffer_xyz";
  REQUIRE_FALSE(Reader::connect(UNKNOWN));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A ring outlives its writer until removed", "[spmcq]") {
  const auto ring = TestRing{};
  const auto& name = ring.name;
  REQUIRE_FALSE(Reader::exists(name));
  {
    auto maybe_writer = Writer::create(name, Config{ .frame_length = 8U, .num_frames = 4U });
    REQUIRE(maybe_writer);
    REQUIRE(Reader::exists(name));
    REQUIRE_FALSE(Writer::remove(name));  // not while its writer is alive
  }
  REQUIRE(Reader::exists(name));
  REQUIRE(Writer::remove(name));
  REQUIRE_FALSE(Reader::exists(name));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Readers read on through a writer restart", "[spmcq]") {
  const auto ring = TestRing{};
  const auto& name = ring.name;
  const auto config = Config{ .frame_length = 8U, .num_frames = 4U };
  auto writer = Writer::create(name, config);
  REQUIRE(writer);
  auto reader = Reader::connect(name);
  REQUIRE(reader);
  REQUIRE(reader->hasWriter());

  writeValue(*writer, 1U);
  writeValue(*writer, 2U);
  REQUIRE(readValue(*reader, Reader::Policy::Next) == std::pair{ Reader::Status::Ok, 1UL });
  writer = std::unexpected{ grape::Error{ "exited" } };  // the writer goes
  REQUIRE_FALSE(reader->hasWriter());
  // What it wrote is still there
  REQUIRE(readValue(*reader, Reader::Policy::Next) == std::pair{ Reader::Status::Ok, 2UL });
  REQUIRE(readValue(*reader, Reader::Policy::Next).first == Reader::Status::Empty);

  // A new writer continues the same ring
  writer = Writer::create(name, config);
  REQUIRE(writer);
  REQUIRE(reader->hasWriter());
  writeValue(*writer, 3U);
  REQUIRE(readValue(*reader, Reader::Policy::Next) == std::pair{ Reader::Status::Ok, 3UL });
  REQUIRE_FALSE(reader->isRetired());
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A writer that crashed is replaced, and readers read on", "[spmcq]") {
  const auto ring = TestRing{};
  const auto& name = ring.name;
  const auto config = Config{ .frame_length = 8U, .num_frames = 4U };

  // The writer is killed in a child process: no destructor runs
  const auto child = ::fork();
  REQUIRE(child >= 0);
  if (child == 0) {
    auto writer = Writer::create(name, config);
    if (writer) {
      writeValue(*writer, 1U);
    }
    std::ignore = ::raise(SIGKILL);
  }
  auto status = 0;
  REQUIRE(::waitpid(child, &status, 0) == child);
  REQUIRE(WIFSIGNALED(status));

  auto reader = Reader::connect(name);
  REQUIRE(reader);
  REQUIRE_FALSE(reader->hasWriter());
  REQUIRE(readValue(*reader, Reader::Policy::Next) == std::pair{ Reader::Status::Ok, 1UL });

  auto writer = Writer::create(name, config);
  REQUIRE(writer);
  writeValue(*writer, 2U);
  REQUIRE(readValue(*reader, Reader::Policy::Next) == std::pair{ Reader::Status::Ok, 2UL });
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A frame being written when its writer is killed is never read", "[spmcq]") {
  // The writer dies half way through overwriting the oldest frame, the one a lagging reader reads
  // next. Its frame index is write_count, which no reader accepts: the reader reports the frames
  // dropped, never the torn one. A new writer overwrites it and readers read on.
  const auto ring = TestRing{};
  const auto& name = ring.name;
  static constexpr auto FRAME_LENGTH = 64U;
  static constexpr auto NUM_FRAMES = 4U;
  const auto config = Config{ .frame_length = FRAME_LENGTH, .num_frames = NUM_FRAMES };
  const auto fill = [](std::uint8_t value) {
    return [value](std::span<std::byte> frame) -> bool {
      std::ranges::fill(frame, static_cast<std::byte>(value));
      return true;
    };
  };

  // Frame 0, then a reader that has not read it yet
  {
    auto writer = Writer::create(name, config);
    REQUIRE(writer);
    writer->visit(fill(0U));
  }
  auto reader = Reader::connect(name);
  REQUIRE(reader);

  const auto child = ::fork();
  REQUIRE(child >= 0);
  if (child == 0) {
    auto writer = Writer::create(name, config);
    if (writer) {
      for (auto value = std::uint8_t{ 1 }; value < NUM_FRAMES; ++value) {
        writer->visit(fill(value));
      }
      // Frame 4 goes where frame 0 is: write half of it, and die
      writer->visit([](std::span<std::byte> frame) -> bool {
        std::ranges::fill(frame.first(frame.size() / 2), std::byte{ 0xFF });
        std::ignore = ::raise(SIGKILL);
        return true;
      });
    }
    ::_exit(1);
  }
  auto status = 0;
  REQUIRE(::waitpid(child, &status, 0) == child);
  REQUIRE(WIFSIGNALED(status));

  auto frame = std::vector<std::byte>{};
  const auto copy = [&frame](std::span<const std::byte> data) -> bool {
    frame.assign(data.begin(), data.end());
    return true;
  };
  const auto uniform = [&frame](std::uint8_t value) {
    return std::ranges::all_of(frame,
                               [value](std::byte byte) { return byte == std::byte{ value }; });
  };
  REQUIRE(reader->visit(copy) == Reader::Status::Dropped);  // frame 0 is gone, and 4 is torn
  REQUIRE(reader->visit(copy) == Reader::Status::Empty);

  auto writer = Writer::create(name, config);
  REQUIRE(writer);
  writer->visit(fill(4U));
  REQUIRE(reader->visit(copy) == Reader::Status::Ok);
  REQUIRE(uniform(4U));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A writer with another configuration retires the ring", "[spmcq]") {
  const auto ring = TestRing{};
  const auto& name = ring.name;
  auto writer = Writer::create(name, Config{ .frame_length = 8U, .num_frames = 4U });
  REQUIRE(writer);
  const auto old_reader = Reader::connect(name);
  REQUIRE(old_reader);
  writer = std::unexpected{ grape::Error{ "exited" } };

  // Frames of another size: readers of the old ring could not interpret them
  writer = Writer::create(name, Config{ .frame_length = 16U, .num_frames = 4U });
  REQUIRE(writer);
  REQUIRE(old_reader->isRetired());
  const auto new_reader = Reader::connect(name);
  REQUIRE(new_reader);
  REQUIRE(new_reader->config().frame_length == 16U);
  REQUIRE_FALSE(new_reader->isRetired());

  // So does other metadata
  writer = std::unexpected{ grape::Error{ "exited" } };
  const auto tag = std::array{ std::byte{ 1 } };
  writer = Writer::create(name, Config{ .frame_length = 16U, .num_frames = 4U }, tag);
  REQUIRE(writer);
  REQUIRE(new_reader->isRetired());
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A ring whose creator died before sizing it is taken over", "[spmcq]") {
  const auto ring = TestRing{};
  const auto& name = ring.name;
  // What a creator killed between creating and sizing the shared memory leaves
  const auto fd = ::shm_open(std::format("/{}", name).c_str(), O_CREAT | O_RDWR, S_IRUSR | S_IWUSR);
  REQUIRE(fd >= 0);
  ::close(fd);
  REQUIRE_FALSE(Reader::connect(name));

  auto writer = Writer::create(name, Config{ .frame_length = 8U, .num_frames = 4U });
  REQUIRE(writer);
  writeValue(*writer, 1U);
  auto reader = Reader::connect(name);
  REQUIRE(reader);
  REQUIRE(readValue(*reader, Reader::Policy::Next) == std::pair{ Reader::Status::Ok, 1UL });
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A ring whose creator died before it was ready is replaced", "[spmcq]") {
  const auto ring = TestRing{};
  const auto& name = ring.name;
  // What a creator killed while writing the control block leaves: sized, never marked ready
  static constexpr auto SIZE = 4096;
  const auto fd = ::shm_open(std::format("/{}", name).c_str(), O_CREAT | O_RDWR, S_IRUSR | S_IWUSR);
  REQUIRE(fd >= 0);
  REQUIRE(::ftruncate(fd, SIZE) == 0);
  ::close(fd);
  REQUIRE_FALSE(Reader::connect(name));

  auto writer = Writer::create(name, Config{ .frame_length = 8U, .num_frames = 4U });
  REQUIRE(writer);
  writeValue(*writer, 1U);
  auto reader = Reader::connect(name);
  REQUIRE(reader);
  REQUIRE(readValue(*reader, Reader::Policy::Next) == std::pair{ Reader::Status::Ok, 1UL });
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("A ring made by the older spmcq is neither replaced nor removed", "[spmcq]") {
  // Its writer takes no lock, so it may be alive although the ring is not locked. Replacing the
  // ring would leave two writers, and that writer's destructor would then unlink the replacement.
  const auto shm_name = std::format("/{}", uniqueName());
  const auto fd = ::shm_open(shm_name.c_str(), O_CREAT | O_RDWR, S_IRUSR | S_IWUSR);
  REQUIRE(fd >= 0);
  const auto unlink = grape::ScopeGuard{ [&shm_name] { ::shm_unlink(shm_name.c_str()); } };
  static constexpr auto SIZE = 4096;
  static constexpr auto MAGIC_OFFSET = 40;
  static constexpr auto LEGACY_MAGIC = std::uint64_t{ 0x00465542434D5053U };  // "SPMCBUF\0"
  REQUIRE(::ftruncate(fd, SIZE) == 0);
  REQUIRE(::pwrite(fd, &LEGACY_MAGIC, sizeof(LEGACY_MAGIC), MAGIC_OFFSET) ==
          static_cast<ssize_t>(sizeof(LEGACY_MAGIC)));
  ::close(fd);

  REQUIRE_FALSE(Writer::create(shm_name, Config{ .frame_length = 8U, .num_frames = 4U }));
  REQUIRE_FALSE(Writer::remove(shm_name));
  REQUIRE(Reader::exists(shm_name));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Removing a ring retires it for its readers", "[spmcq]") {
  const auto ring = TestRing{};
  const auto& name = ring.name;
  auto writer = Writer::create(name, Config{ .frame_length = 8U, .num_frames = 4U });
  REQUIRE(writer);
  const auto reader = Reader::connect(name);
  REQUIRE(reader);
  writer = std::unexpected{ grape::Error{ "exited" } };

  REQUIRE(Writer::remove(name));
  REQUIRE(reader->isRetired());
  REQUIRE_FALSE(Writer::remove(name));  // already gone
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Racing writers and removals never leave two writers", "[spmcq]") {
  // Threads create, replace (two configurations) and remove one ring as fast as they can. At any
  // time at most one writer may be alive, and the name must refer to its ring: a reader connecting
  // by name reads what it wrote. Locks are per open file description, so threads of one process
  // contend as processes would.
  const auto ring = TestRing{};
  const auto& name = ring.name;
  static constexpr auto NUM_THREADS = 8;
  static constexpr auto ITERATIONS = 400;
  static constexpr auto REMOVE_EVERY = 4;
  auto live = std::atomic_int{ 0 };
  auto two_writers = std::atomic_int{ 0 };
  auto lost_name = std::atomic_int{ 0 };
  auto created = std::atomic_int{ 0 };
  {
    auto threads = std::vector<std::jthread>{};
    for (auto thread = 0; thread < NUM_THREADS; ++thread) {
      threads.emplace_back([&, thread] {
        const auto frame_length = (thread % 2 == 0) ? 8UZ : 16UZ;
        const auto config = Config{ .frame_length = frame_length, .num_frames = 4U };
        for (auto i = 0; i < ITERATIONS; ++i) {
          if (i % REMOVE_EVERY == REMOVE_EVERY - 1) {
            std::ignore = Writer::remove(name);
            continue;
          }
          auto writer = Writer::create(name, config);
          if (not writer) {
            continue;  // another writer, or a removal, holds it
          }
          created.fetch_add(1);
          if (live.fetch_add(1) != 0) {
            two_writers.fetch_add(1);
          }
          const auto token = (static_cast<std::uint64_t>(thread) * ITERATIONS) +
                             static_cast<std::uint64_t>(i) + 1U;
          writeValue(*writer, token);
          auto reader = Reader::connect(name);
          if (not reader or (reader->config().frame_length != frame_length) or
              (readValue(*reader, Reader::Policy::Latest) !=
               std::pair{ Reader::Status::Ok, token })) {
            lost_name.fetch_add(1);
          }
          live.fetch_sub(1);  // before the writer goes, at the end of the scope
        }
      });
    }
  }
  CHECK(created.load() > NUM_THREADS);
  CHECK(two_writers.load() == 0);
  CHECK(lost_name.load() == 0);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Reader config matches writer config", "[spmcq]") {
  const auto ring = TestRing{};
  const auto& name = ring.name;
  static constexpr auto CFG = Config{ .frame_length = 16U, .num_frames = 7U };
  auto maybe_writer = Writer::create(name, CFG);
  REQUIRE(maybe_writer);
  auto maybe_reader = Reader::connect(name);
  REQUIRE(maybe_reader);

  const auto cfg = maybe_reader.value().config();
  REQUIRE(cfg.frame_length == CFG.frame_length);
  REQUIRE(cfg.num_frames == CFG.num_frames);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Multiple readers independently track their own read position", "[spmcq]") {
  static constexpr auto NUM_FRAMES = 4UZ;
  const auto ring = TestRing{};
  const auto& name = ring.name;
  auto maybe_writer = Writer::create(name, Config{ .frame_length = 8U, .num_frames = NUM_FRAMES });
  REQUIRE(maybe_writer);
  auto& writer = maybe_writer.value();
  auto maybe_reader_a = Reader::connect(name);
  REQUIRE(maybe_reader_a);
  auto maybe_reader_b = Reader::connect(name);
  REQUIRE(maybe_reader_b);
  auto& reader_a = maybe_reader_a.value();
  auto& reader_b = maybe_reader_b.value();

  writeValue(writer, 10U);
  writeValue(writer, 20U);

  // Both readers independently read the same two frames in order.
  const auto [sa1, va1] = readValue(reader_a, Reader::Policy::Next);
  const auto [sb1, vb1] = readValue(reader_b, Reader::Policy::Next);
  REQUIRE(sa1 == Reader::Status::Ok);
  REQUIRE(sb1 == Reader::Status::Ok);
  REQUIRE(va1 == 10U);
  REQUIRE(vb1 == 10U);

  const auto [sa2, va2] = readValue(reader_a, Reader::Policy::Next);
  const auto [sb2, vb2] = readValue(reader_b, Reader::Policy::Next);
  REQUIRE(sa2 == Reader::Status::Ok);
  REQUIRE(sb2 == Reader::Status::Ok);
  REQUIRE(va2 == 20U);
  REQUIRE(vb2 == 20U);

  // Reader A drained, reader B continues from its own position (also drained).
  REQUIRE(readValue(reader_a, Reader::Policy::Next).first == Reader::Status::Empty);
  REQUIRE(readValue(reader_b, Reader::Policy::Next).first == Reader::Status::Empty);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Concurrent writer and reader", "[spmcq]") {
  static constexpr auto NUM_WRITES = 1000UZ;
  static constexpr auto CAPACITY = NUM_WRITES + 1UZ;  // large enough to avoid lapping
  const auto ring = TestRing{};
  const auto& name = ring.name;
  auto maybe_writer = Writer::create(name, Config{ .frame_length = 8U, .num_frames = CAPACITY });
  REQUIRE(maybe_writer);
  auto maybe_reader = Reader::connect(name);
  REQUIRE(maybe_reader);
  auto& writer = maybe_writer.value();
  auto& reader = maybe_reader.value();

  std::atomic<bool> done{ false };

  std::thread producer([&writer, &done] {
    for (std::uint64_t i = 0; i < NUM_WRITES; ++i) {
      writeValue(writer, i);
    }
    done.store(true, std::memory_order_release);
  });

  std::uint64_t reads = 0;
  while (reads < NUM_WRITES) {
    const auto [status, value] = readValue(reader, Reader::Policy::Next);
    if (status == Reader::Status::Ok) {
      ++reads;
    }
  }
  REQUIRE(reads == NUM_WRITES);

  producer.join();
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

  const auto ring = TestRing{};
  const auto& name = ring.name;
  auto maybe_writer =
      Writer::create(name, Config{ .frame_length = FRAME_LENGTH, .num_frames = NUM_FRAMES });
  REQUIRE(maybe_writer);
  auto& writer = maybe_writer.value();

  std::atomic<bool> done{ false };
  std::atomic<std::uint64_t> num_ok{ 0 };
  std::atomic<std::uint64_t> num_dropped{ 0 };
  std::atomic<std::uint64_t> num_torn{ 0 };

  std::vector<std::jthread> readers;
  readers.reserve(NUM_READERS);
  for (auto idx = 0UZ; idx < NUM_READERS; ++idx) {
    auto maybe_reader = Reader::connect(name);
    REQUIRE(maybe_reader);
    readers.emplace_back([reader = std::move(maybe_reader.value()), &done, &num_ok, &num_dropped,
                          &num_torn] mutable {
      auto snapshot = std::array<std::byte, FRAME_LENGTH>{};
      while (not done.load(std::memory_order_acquire)) {
        const auto status = reader.visit([&snapshot](std::span<const std::byte> frame) {
          std::ranges::copy(frame, snapshot.begin());
          return true;
        });
        if (status == Reader::Status::Ok) {
          num_ok.fetch_add(1, std::memory_order_relaxed);
          const auto first = snapshot.front();
          if (not std::ranges::all_of(snapshot, [first](auto byte) { return byte == first; })) {
            num_torn.fetch_add(1, std::memory_order_relaxed);
          }
        } else if (status == Reader::Status::Dropped) {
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

//-------------------------------------------------------------------------------------------------
TEST_CASE("Writer does not advance if write function returns false", "[spmcq]") {
  const auto ring = TestRing{};
  const auto& name = ring.name;
  auto maybe_writer = Writer::create(name, Config{ .frame_length = 8U, .num_frames = 4U });
  REQUIRE(maybe_writer);
  auto& writer = maybe_writer.value();
  auto maybe_reader = Reader::connect(name);
  REQUIRE(maybe_reader);
  auto& reader = maybe_reader.value();

  // Write a valid frame
  writeValue(writer, 123U);
  REQUIRE(readValue(reader, Reader::Policy::Next).first == Reader::Status::Ok);

  // Attempt to write a frame but return false to abort; write count should not advance
  writer.visit([](std::span<std::byte>) { return false; });
  REQUIRE(readValue(reader, Reader::Policy::Next).first == Reader::Status::Empty);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Reader does not advance if read function returns false", "[spmcq]") {
  const auto ring = TestRing{};
  const auto& name = ring.name;
  auto maybe_writer = Writer::create(name, Config{ .frame_length = 8U, .num_frames = 4U });
  REQUIRE(maybe_writer);
  auto& writer = maybe_writer.value();
  auto maybe_reader = Reader::connect(name);
  REQUIRE(maybe_reader);
  auto& reader = maybe_reader.value();

  // Write a valid frame
  static constexpr auto TEST_VALUE = std::uint64_t{ 123 };
  writeValue(writer, TEST_VALUE);

  // Attempt to read a frame but return false to abort; read count should not advance
  REQUIRE(reader.visit([](std::span<const std::byte>) { return false; }) ==
          Reader::Status::Canceled);

  // next successful read returns the frame
  auto [status, value] = readValue(reader, Reader::Policy::Next);
  REQUIRE(status == Reader::Status::Ok);
  REQUIRE(value == TEST_VALUE);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Reader policy Latest skips to latest frame", "[spmcq]") {
  static constexpr auto NUM_FRAMES = 4UZ;
  const auto ring = TestRing{};
  const auto& name = ring.name;
  auto maybe_writer = Writer::create(name, Config{ .frame_length = 8U, .num_frames = NUM_FRAMES });
  REQUIRE(maybe_writer);
  auto& writer = maybe_writer.value();
  auto maybe_reader = Reader::connect(name);
  REQUIRE(maybe_reader);
  auto& reader = maybe_reader.value();

  writeValue(writer, 1UL);
  writeValue(writer, 2UL);
  writeValue(writer, 3UL);

  // first read should be 1U, latest read should be 3U
  const auto [status1, value1] = readValue(reader, Reader::Policy::Next);
  REQUIRE(status1 == Reader::Status::Ok);
  REQUIRE(value1 == 1UL);

  const auto [status2, value2] = readValue(reader, Reader::Policy::Latest);
  REQUIRE(status2 == Reader::Status::Ok);
  REQUIRE(value2 == 3UL);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Zero metadata bytes: reader metadata is empty", "[spmcq]") {
  const auto ring = TestRing{};
  const auto& name = ring.name;
  auto maybe_writer = Writer::create(name, Config{ .frame_length = 8U, .num_frames = 4U });
  REQUIRE(maybe_writer);
  auto maybe_reader = Reader::connect(name);
  REQUIRE(maybe_reader);

  REQUIRE(maybe_reader.value().metadata().empty());
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Non-empty metadata is accessible to reader", "[spmcq]") {
  const auto ring = TestRing{};
  const auto& name = ring.name;
  static constexpr std::array<std::byte, 5U> META{
    std::byte{ 0x01 }, std::byte{ 0x02 }, std::byte{ 0x03 }, std::byte{ 0x04 }, std::byte{ 0x05 },
  };
  auto maybe_writer = Writer::create(name, Config{ .frame_length = 8U, .num_frames = 4U },
                                     std::span<const std::byte>{ META.data(), META.size() });
  REQUIRE(maybe_writer);
  auto maybe_reader = Reader::connect(name);
  REQUIRE(maybe_reader);

  const auto meta = maybe_reader.value().metadata();
  REQUIRE(meta.size() == META.size());
  REQUIRE(std::equal(meta.begin(), meta.end(), META.begin()));
}
// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
