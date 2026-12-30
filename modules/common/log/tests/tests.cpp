//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <unistd.h>

#include "catch2/catch_test_macros.hpp"
#include "grape/compiler_attributes.h"
#include "grape/exception.h"
#include "grape/log/logger.h"
#include "grape/log/sinks/file_sink.h"

namespace {

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

// A log sink for testing
class TestLogSink : public grape::log::Sink {
public:
  void write(std::span<const grape::log::Record> records) override {
    for (const auto& record : records) {
      stream_.append(record.message.cStr());
    }
    num_logs_.fetch_add(records.size(), std::memory_order_relaxed);
  }

  [[nodiscard]] auto stream() const GRAPE_LIFETIMEBOUND -> const std::string& {
    return stream_;
  }

  [[nodiscard]] auto numLogs() const -> std::size_t {
    return num_logs_.load();
  }

private:
  std::atomic_size_t num_logs_{ 0 };
  std::string stream_;
};

// Polls until the condition holds, so that tests wait only as long as the logger needs
template <typename Predicate>
auto waitFor(const Predicate& condition) -> bool {
  using namespace std::chrono_literals;
  static constexpr auto TIMEOUT = 5s;
  static constexpr auto POLL_PERIOD = 1ms;
  const auto deadline = std::chrono::steady_clock::now() + TIMEOUT;
  while (not condition() and std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(POLL_PERIOD);
  }
  return condition();
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Basic logging api works", "[log]") {
  auto config = grape::log::Config();
  config.threshold = grape::log::Severity::Debug;
  config.sink = std::make_shared<TestLogSink>();

  auto logger = grape::log::Logger(std::move(config));

  /// Explicitly specify variadic template arguments types list
  grape::log::Log<int, float>(logger, grape::log::Severity::Info, "{} {}", 5, 3.14F,
                              std::source_location::current());

  /// Use the deduction guide for arguments with defaulted source location
  grape::log::Log(logger, grape::log::Severity::Info, "{} {}", 5, 3.14);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Custom sink and threshold settings are respected", "[log]") {
  static constexpr auto QUEUE_CAPACITY = 10U;
  const auto sink = std::make_shared<TestLogSink>();
  auto config = grape::log::Config();
  config.sink = sink;
  config.queue_capacity = QUEUE_CAPACITY;
  config.threshold = grape::log::Severity::Note;

  auto logger = std::make_unique<grape::log::Logger>(std::move(config));

  const auto* const log_str = "This should appear in logs";
  grape::log::Log(*logger, grape::log::Severity::Error, "{}", log_str);  //!< above threshold
  grape::log::Log(*logger, grape::log::Severity::Debug,
                  "This should not appear in logs");  //!< below threshold
  logger.reset();  //!< destroying the logger forces queue to flush
  REQUIRE(sink->stream() == log_str);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Queue capacity and flush period are respected", "[log]") {
  using namespace std::chrono_literals;
  static constexpr auto FLUSH_PERIOD = 200ms;
  static constexpr auto QUEUE_CAPACITY = 5U;
  const auto sink = std::make_shared<TestLogSink>();
  auto config = grape::log::Config();
  config.sink = sink;
  config.queue_capacity = QUEUE_CAPACITY;
  config.flush_period = FLUSH_PERIOD;
  config.threshold = grape::log::Severity::Debug;

  auto logger = grape::log::Logger(std::move(config));

  // push messages beyond queue capacity before the logs get flushed
  static constexpr auto NUM_MESSAGES = QUEUE_CAPACITY * 3;
  for (std::size_t i = 0; i < NUM_MESSAGES; ++i) {
    grape::log::Log(logger, grape::log::Severity::Debug, "Message no. {}", i);
  }
  REQUIRE(sink->numLogs() == 0);  //!< not flushed yet
  REQUIRE(waitFor([&sink] { return sink->numLogs() > 0; }));
  REQUIRE(sink->numLogs() == QUEUE_CAPACITY + 1);  //!< includes record indicating missed count
  REQUIRE(logger.missedLogs() == NUM_MESSAGES - QUEUE_CAPACITY);  //!< check overflow
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Sink receives records in batches, not one at a time", "[log]") {
  // Only the logger's thread calls the sink, and the test reads the batch sizes after destroying
  // the logger, which joins it.
  struct BatchSink : public grape::log::Sink {
    void write(std::span<const grape::log::Record> records) override {
      batch_sizes.push_back(records.size());
    }
    std::vector<std::size_t> batch_sizes;
  };

  static constexpr auto NUM_MESSAGES = 1000U;
  const auto sink = std::make_shared<BatchSink>();
  auto config = grape::log::Config();
  config.sink = sink;
  config.queue_capacity = NUM_MESSAGES;
  config.threshold = grape::log::Severity::Debug;
  auto logger = std::make_unique<grape::log::Logger>(std::move(config));
  for (auto i = 0U; i < NUM_MESSAGES; ++i) {
    grape::log::Log(*logger, grape::log::Severity::Debug, "Message no. {}", i);
  }
  logger.reset();  //!< destroying the logger forces queue to flush

  const auto& sizes = sink->batch_sizes;
  REQUIRE(std::ranges::fold_left(sizes, 0UZ, std::plus{}) == NUM_MESSAGES);
  REQUIRE(std::ranges::find(sizes, 0UZ) == sizes.end());  //!< no empty batches
  REQUIRE(sizes.size() < NUM_MESSAGES);                   //!< not once per record
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("File sink writes every record, and each batch reaches the file", "[log]") {
  using namespace std::chrono_literals;
  using FileSink = grape::log::FileSink<grape::log::DefaultFormatter>;
  static constexpr auto FLUSH_PERIOD = 10ms;
  static constexpr auto NUM_MESSAGES = 1000U;

  const auto path = std::filesystem::temp_directory_path() /
                    std::format("grape_log_file_sink_test_{}.txt", ::getpid());
  const auto read_lines = [&path] {
    auto lines = std::vector<std::string>();
    auto file = std::ifstream(path);
    for (auto line = std::string(); std::getline(file, line);) {
      lines.push_back(line);
    }
    return lines;
  };

  auto config = grape::log::Config();
  config.sink = std::make_shared<FileSink>(path, false);
  config.queue_capacity = NUM_MESSAGES;
  config.flush_period = FLUSH_PERIOD;
  config.threshold = grape::log::Severity::Debug;
  auto logger = std::make_unique<grape::log::Logger>(std::move(config));

  // A batch reaches the file within a flush period, while the logger is still running
  grape::log::Log(*logger, grape::log::Severity::Info, "First message");
  REQUIRE(waitFor([&read_lines] { return not read_lines().empty(); }));
  auto lines = read_lines();
  REQUIRE(lines.size() == 1);
  REQUIRE(lines.front().contains("] [Info] [tests.cpp:"));
  REQUIRE(lines.front().ends_with("] First message"));

  // Every record is written, in order
  for (auto i = 1U; i < NUM_MESSAGES; ++i) {
    grape::log::Log(*logger, grape::log::Severity::Info, "Message no. {}", i);
  }
  logger.reset();
  lines = read_lines();
  REQUIRE(lines.size() == NUM_MESSAGES);
  for (auto i = 1U; i < NUM_MESSAGES; ++i) {
    REQUIRE(lines.at(i).ends_with(std::format("Message no. {}", i)));
  }
  std::filesystem::remove(path);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Records the sink fails to write are reported as missed", "[log]") {
  using namespace std::chrono_literals;
  static constexpr auto FLUSH_PERIOD = 10ms;
  static constexpr auto NUM_MESSAGES = 100U;

  // Fails its first write, then writes. Only the logger's thread calls it, and the test reads the
  // messages after destroying the logger, which joins it.
  struct FailOnceSink : public grape::log::Sink {
    void write(std::span<const grape::log::Record> records) override {
      if (not failed) {
        failed = true;
        grape::panic("Sink failure");
      }
      for (const auto& record : records) {
        messages.emplace_back(record.message.cStr());
      }
    }
    bool failed{ false };
    std::vector<std::string> messages;
  };

  const auto sink = std::make_shared<FailOnceSink>();
  auto config = grape::log::Config();
  config.sink = sink;
  config.queue_capacity = NUM_MESSAGES;
  config.flush_period = FLUSH_PERIOD;
  config.threshold = grape::log::Severity::Debug;
  auto logger = std::make_unique<grape::log::Logger>(std::move(config));
  for (auto i = 0U; i < NUM_MESSAGES; ++i) {
    grape::log::Log(*logger, grape::log::Severity::Debug, "Message no. {}", i);
  }
  REQUIRE(waitFor([&logger] { return logger->missedLogs() > 0; }));  //!< the first flush fails
  const auto num_missed = logger->missedLogs();
  REQUIRE(num_missed > 0);
  REQUIRE(num_missed <= NUM_MESSAGES);
  logger.reset();

  // the records not lost are written, followed by a note of how many were
  const auto& messages = sink->messages;
  REQUIRE(messages.size() == NUM_MESSAGES - num_missed + 1);
  REQUIRE(messages.back() == std::format("{} records missed", num_missed));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("File sink failures are reported as missed records", "[log]") {
  using namespace std::chrono_literals;
  using FileSink = grape::log::FileSink<grape::log::DefaultFormatter>;
  static constexpr auto FLUSH_PERIOD = 10ms;
  static constexpr auto NUM_MESSAGES = 100U;
  static constexpr auto FULL_DEVICE = "/dev/full";  //!< every write fails with ENOSPC
  if (not std::filesystem::exists(FULL_DEVICE)) {
    SKIP("Requires /dev/full");
  }

  auto config = grape::log::Config();
  config.sink = std::make_shared<FileSink>(FULL_DEVICE);
  config.queue_capacity = NUM_MESSAGES;
  config.flush_period = FLUSH_PERIOD;
  config.threshold = grape::log::Severity::Debug;
  auto logger = grape::log::Logger(std::move(config));
  for (auto i = 0U; i < NUM_MESSAGES; ++i) {
    grape::log::Log(logger, grape::log::Severity::Debug, "Message no. {}", i);
  }
  REQUIRE(waitFor([&logger] { return logger.missedLogs() == NUM_MESSAGES; }));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Sink failure is reported once, and so is recovery", "[log]") {
  using namespace std::chrono_literals;
  static constexpr auto FLUSH_PERIOD = 10ms;

  // Fails while told to. Only the logger's thread writes messages, and the test reads them after
  // destroying the logger, which joins it.
  struct FlakySink : public grape::log::Sink {
    void write(std::span<const grape::log::Record> records) override {
      if (failing) {
        grape::panic("Sink failure");
      }
      for (const auto& record : records) {
        messages.emplace_back(record.message.cStr());
      }
    }
    std::atomic_bool failing{ true };
    std::vector<std::string> messages;
  };

  // capture what the logger reports on standard error
  const auto path = std::filesystem::temp_directory_path() /
                    std::format("grape_log_stderr_test_{}.txt", ::getpid());
  (void)std::fflush(stderr);
  const auto stderr_fd = ::dup(STDERR_FILENO);
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
  const auto capture_fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
  REQUIRE(stderr_fd >= 0);
  REQUIRE(capture_fd >= 0);
  ::dup2(capture_fd, STDERR_FILENO);
  ::close(capture_fd);

  const auto read_report = [&path] {
    auto file = std::ifstream(path);
    return std::string(std::istreambuf_iterator<char>(file), {});
  };
  const auto sink = std::make_shared<FlakySink>();
  auto config = grape::log::Config();
  config.sink = sink;
  config.flush_period = FLUSH_PERIOD;
  config.threshold = grape::log::Severity::Debug;
  auto logger = std::make_unique<grape::log::Logger>(std::move(config));
  grape::log::Log(*logger, grape::log::Severity::Info, "Lost message");
  const auto reported = [&read_report](std::string_view text) {
    return waitFor([&read_report, text] { return read_report().contains(text); });
  };
  REQUIRE(reported("Log sink failed"));  //!< fails on every flush
  sink->failing = false;
  REQUIRE(reported("Log sink recovered"));
  logger.reset();

  (void)std::fflush(stderr);
  ::dup2(stderr_fd, STDERR_FILENO);
  ::close(stderr_fd);
  const auto report = read_report();
  std::filesystem::remove(path);

  static constexpr auto FAILED = std::string_view("Log sink failed");
  static constexpr auto RECOVERED = std::string_view("Log sink recovered");
  const auto count = [&report](std::string_view text) {
    return std::ranges::distance(std::views::split(report, text)) - 1;
  };
  REQUIRE(count(FAILED) == 1);
  REQUIRE(count("Exception: Sink failure") == 1);
  REQUIRE(count(RECOVERED) == 1);
  REQUIRE(report.find(FAILED) < report.find(RECOVERED));
  REQUIRE(sink->messages == std::vector<std::string>{ "1 records missed" });
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
