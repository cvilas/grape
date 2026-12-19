//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

#include "grape/log/logger.h"

#include <algorithm>
#include <cassert>
#include <condition_variable>
#include <cstdio>  // for fputs, stderr
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "grape/exception.h"
#include "grape/log/severity.h"
#include "grape/log/sinks/sink.h"

namespace {
constexpr auto MAX_BATCH_SIZE = 64UZ;
}  // namespace

namespace grape::log {

struct Logger::Backend {
  std::uint32_t missed_logs{ 0 };
  bool sink_failing{ false };  //!< failures are reported once, until the sink writes again
  std::size_t max_batch_size{ 0 };
  std::vector<Record> batch;  //!< reused across flushes, with room for the missed-logs record
  std::mutex wait_mutex;
  std::condition_variable_any wait_condition;
  std::jthread sink_thread;
};

//-------------------------------------------------------------------------------------------------
Logger::Logger(Config&& config)
  : queue_({ .frame_length = sizeof(Record), .num_frames = config.queue_capacity })
  , backend_(std::make_unique<Backend>())
  , config_(std::move(config)) {
  backend_->max_batch_size = std::min(config_.queue_capacity, MAX_BATCH_SIZE);
  backend_->batch.reserve(backend_->max_batch_size + 1);
  backend_->sink_thread = std::jthread([this](const std::stop_token& st) -> auto { sinkLoop(st); });
}

//-------------------------------------------------------------------------------------------------
Logger::~Logger() {
  backend_->sink_thread.request_stop();
  backend_->sink_thread.join();
}

//-------------------------------------------------------------------------------------------------
void Logger::sinkLoop(const std::stop_token& st) noexcept {
  for (;;) {
    {
      auto lock = std::unique_lock{ backend_->wait_mutex };
      if (backend_->wait_condition.wait_for(lock, st, config_.flush_period,
                                            [&st] { return st.stop_requested(); })) {
        break;
      }
    }
    flush();
  }
  flush();
}

//-------------------------------------------------------------------------------------------------
void Logger::flush() noexcept {
  auto& batch = backend_->batch;
  auto num_unwritten = 0UZ;  //!< records taken off the queue and not yet written
  try {
    const auto max_batch_size = backend_->max_batch_size;
    const auto record_reader = [&batch](std::span<const std::byte> frame) -> void {
      assert(sizeof(Record) == frame.size_bytes());
      // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
      batch.push_back(*reinterpret_cast<const Record*>(frame.data()));
    };

    // pass records on in batches until the queue is drained
    auto drained = false;
    while (not drained) {
      batch.clear();
      while (batch.size() < max_batch_size and queue_.visitToRead(record_reader)) {
      }
      num_unwritten = batch.size();
      drained = (num_unwritten < max_batch_size);

      // make a note of number of logs missed
      const auto missed_logs = missed_logs_.load(std::memory_order_relaxed);
      if (backend_->missed_logs != missed_logs) {
        batch.push_back({
            .timestamp{ WallClock::now() },                                        //
            .location{ std::source_location::current() },                          //
            .logger_name{ config_.logger_name },                                   //
            .message{ "{} records missed", missed_logs - backend_->missed_logs },  //
            .severity = Severity::Warn,
        });
      }

      if (config_.sink != nullptr and not batch.empty()) {
        config_.sink->write(batch);
        if (backend_->sink_failing) {
          backend_->sink_failing = false;
          (void)std::fputs("Log sink recovered\n", stderr);
        }
      }
      backend_->missed_logs = missed_logs;
      num_unwritten = 0;
    }
  } catch (...) {
    // count the batch as missed, so the next flush reports it along with any earlier misses
    missed_logs_.fetch_add(static_cast<std::uint32_t>(num_unwritten), std::memory_order_relaxed);
    if (not backend_->sink_failing) {
      backend_->sink_failing = true;
      (void)std::fputs("Log sink failed. Repeats are not reported until it recovers.", stderr);
      grape::Exception::print();
      (void)std::fputs("\n", stderr);
    }
  }
}
}  // namespace grape::log
