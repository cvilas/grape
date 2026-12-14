//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include <unistd.h>

#include "catch2/catch_test_macros.hpp"
#include "grape/log/logger.h"
#include "grape/log/sinks/file_sink.h"
#include "grape/utils/attributes.h"

namespace {

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

// A log sink for testing
class TestLogSink : public grape::log::Sink {
public:
  void write(const grape::log::Record& record) override {
    num_logs_.fetch_add(1, std::memory_order_relaxed);
    stream_.append(std::format("{}", record.message.cStr()));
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
  static constexpr auto FLUSH_PERIOD = 1s;
  static constexpr auto FLUSH_WAIT_PERIOD = FLUSH_PERIOD + 500ms;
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
  REQUIRE(sink->numLogs() == 0);                   //!< not flushed yet
  std::this_thread::sleep_for(FLUSH_WAIT_PERIOD);  //!< wait for flush
  REQUIRE(sink->numLogs() == QUEUE_CAPACITY + 1);  //!< includes record indicating missed count
  REQUIRE(logger.missedLogs() == NUM_MESSAGES - QUEUE_CAPACITY);  //!< check overflow
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Sink is flushed after each batch of records, not after each record", "[log]") {
  // Records the order of calls to the sink: 'w' for write, 'f' for flush. Only the logger's
  // thread calls it, and the test reads the events after destroying the logger, which joins it.
  struct EventSink : public grape::log::Sink {
    void write(const grape::log::Record& /*record*/) override {
      events += 'w';
    }
    void flush() override {
      events += 'f';
    }
    std::string events;
  };

  static constexpr auto NUM_MESSAGES = 100U;
  const auto sink = std::make_shared<EventSink>();
  auto config = grape::log::Config();
  config.sink = sink;
  config.queue_capacity = NUM_MESSAGES;
  config.threshold = grape::log::Severity::Debug;
  auto logger = std::make_unique<grape::log::Logger>(std::move(config));
  for (auto i = 0U; i < NUM_MESSAGES; ++i) {
    grape::log::Log(*logger, grape::log::Severity::Debug, "Message no. {}", i);
  }
  logger.reset();  //!< destroying the logger forces queue to flush

  const auto& events = sink->events;
  REQUIRE(std::ranges::count(events, 'w') == NUM_MESSAGES);
  REQUIRE(events.back() == 'f');                            //!< everything written is flushed
  REQUIRE(events.find("ff") == std::string::npos);          //!< no flush without new records
  REQUIRE(std::ranges::count(events, 'f') < NUM_MESSAGES);  //!< not once per record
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
  std::this_thread::sleep_for(FLUSH_PERIOD * 20);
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

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
