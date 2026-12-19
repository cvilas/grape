//=================================================================================================
// Copyright (C) 2023 GRAPE Contributors
//=================================================================================================

#define SPDLOG_USE_STD_FORMAT

#include <format>
#include <memory>

#include <benchmark/benchmark.h>

#include "grape/log/sinks/file_sink.h"
#include "grape/log/syslog.h"
#include "spdlog/async.h"
#include "spdlog/sinks/basic_file_sink.h"
#include "spdlog/spdlog.h"

// Compares grape::log with spdlog's asynchronous logger, as both format and write on a background
// thread. Both are given queues that hold every message, so none are dropped or blocked on.
// - "Frontend" benchmarks time the log call alone, as seen by the thread that logs.
// - "EndToEnd" benchmarks also time the background thread writing every line to the file, so they
//   measure wall-clock time: CPU time would count only the thread that logs.

namespace {

constexpr auto NUM_MESSAGES = 1'000'000U;
constexpr auto END_TO_END_RUNS = 5U;

struct Spdlog {
  std::shared_ptr<spdlog::details::thread_pool> pool =
      std::make_shared<spdlog::details::thread_pool>(NUM_MESSAGES, 1);
  std::shared_ptr<spdlog::async_logger> logger = std::make_shared<spdlog::async_logger>(
      "benchmark_spdlogger",
      std::make_shared<spdlog::sinks::basic_file_sink_mt>("benchmark_spdlog_out.txt", true), pool,
      spdlog::async_overflow_policy::block);
};

auto grapeConfig(const char* file_name) -> grape::log::Config {
  using LogSink = grape::log::FileSink<grape::log::DefaultFormatter>;
  auto config = grape::log::Config();
  config.queue_capacity = NUM_MESSAGES;
  config.sink = std::make_shared<LogSink>(file_name, false);
  config.logger_name = "benchmark_grapelog";
  return config;
}

//-------------------------------------------------------------------------------------------------
auto bmSpdlogFrontend(benchmark::State& state) {
  auto spd = Spdlog{};
  auto i = 0uz;
  for (auto _ : state) {
    SPDLOG_LOGGER_INFO(spd.logger, "Log number {:d}", i++);
  }
}

//-------------------------------------------------------------------------------------------------
auto bmGrapeLogFrontend(benchmark::State& state) {
  auto logger = grape::log::Logger(grapeConfig("benchmark_grapelog_out.txt"));
  auto i = 0uz;
  for (auto _ : state) {
    grape::log::Log(logger, grape::log::Severity::Info, "Log number {:d}", i++);
  }
}

//-------------------------------------------------------------------------------------------------
auto bmGrapeSystemLogFrontend(benchmark::State& state) {
  grape::syslog::init(grapeConfig("benchmark_grapesyslog_out.txt"));
  auto i = 0uz;
  for (auto _ : state) {
    grape::syslog::Info("Log number {:d}", i++);
  }
}

//-------------------------------------------------------------------------------------------------
auto bmSpdlogEndToEnd(benchmark::State& state) {
  for (auto _ : state) {
    state.PauseTiming();  // exclude allocating the queue
    auto spd = std::make_unique<Spdlog>();
    state.ResumeTiming();
    for (auto i = 0uz; i < NUM_MESSAGES; ++i) {
      SPDLOG_LOGGER_INFO(spd->logger, "Log number {:d}", i);
    }
    spd.reset();  // waits for the background thread to write every line
  }
  state.SetItemsProcessed(state.iterations() * NUM_MESSAGES);
}

//-------------------------------------------------------------------------------------------------
auto bmGrapeLogEndToEnd(benchmark::State& state) {
  for (auto _ : state) {
    state.PauseTiming();  // exclude allocating the queue
    auto logger = std::make_unique<grape::log::Logger>(grapeConfig("benchmark_grapelog_out.txt"));
    state.ResumeTiming();
    for (auto i = 0uz; i < NUM_MESSAGES; ++i) {
      grape::log::Log(*logger, grape::log::Severity::Info, "Log number {:d}", i);
    }
    logger.reset();  // waits for the background thread to write every line
  }
  state.SetItemsProcessed(state.iterations() * NUM_MESSAGES);
}

BENCHMARK(bmSpdlogFrontend)->Iterations(NUM_MESSAGES);
BENCHMARK(bmGrapeLogFrontend)->Iterations(NUM_MESSAGES);
BENCHMARK(bmGrapeSystemLogFrontend)->Iterations(NUM_MESSAGES);
BENCHMARK(bmSpdlogEndToEnd)
    ->Iterations(END_TO_END_RUNS)
    ->UseRealTime()
    ->Unit(benchmark::kMillisecond);
BENCHMARK(bmGrapeLogEndToEnd)
    ->Iterations(END_TO_END_RUNS)
    ->UseRealTime()
    ->Unit(benchmark::kMillisecond);

}  // namespace
BENCHMARK_MAIN();
