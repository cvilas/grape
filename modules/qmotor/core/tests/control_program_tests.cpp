//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <atomic>
#include <chrono>
#include <cstring>
#include <stdexcept>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "grape/qmotor/control_program.h"
#include "grape/script/script.h"

namespace {

using namespace std::chrono_literals;

struct TestProgram : grape::qmotor::ControlProgram {
  double parameter = 1;
  double output = 0;
  std::atomic<int> starts{ 0 };
  std::atomic<int> stops{ 0 };
  std::atomic<int> steps{ 0 };
  double parameter_at_start = 0;
  bool fail_start = false;
  bool fail_step = false;
  bool fail_stop = false;

  void configure(const grape::script::ConfigTable&) override {
  }
  void pin(grape::probe::PinConfig& pins) override {
    pins.pin("parameter", parameter, grape::probe::Signal::Role::Control);
    pins.pin("output", output, grape::probe::Signal::Role::Watch);
  }
  void start() override {
    parameter_at_start = parameter;
    ++starts;
    if (fail_start) {
      throw std::runtime_error("start failed");
    }
  }
  auto process(double) -> bool override {
    if (fail_step) {
      throw std::runtime_error("step failed");
    }
    output = parameter * 2;
    ++steps;
    return true;
  }
  void stop() override {
    ++stops;
    if (fail_stop) {
      throw std::runtime_error("stop failed");
    }
  }
};

auto waitFor(auto&& predicate) -> bool {
  const auto deadline = std::chrono::steady_clock::now() + 2s;
  while (!predicate() && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(1ms);
  }
  return predicate();
}

TEST_CASE("Runner applies updates at cycle boundaries and restarts", "[qmotor]") {
  auto program = TestProgram{};
  auto samples = std::vector<std::vector<std::byte>>{};
  auto signals = std::vector<grape::probe::Signal>{};
  auto runner = grape::qmotor::Runner(
      program, {}, [&](std::span<const grape::probe::Signal> info,
                       std::span<const std::byte> data) {
        signals.assign(info.begin(), info.end());
        samples.emplace_back(data.begin(), data.end());
      });

  CHECK(runner.set("parameter", 3.0) == grape::probe::Controller::Error::None);
  CHECK(runner.set("output", 3.0) == grape::probe::Controller::Error::RoleMismatch);
  CHECK(runner.set("missing", 3.0) == grape::probe::Controller::Error::SignalNotFound);
  runner.start();
  REQUIRE(waitFor([&] { return program.steps.load() >= 3; }));
  runner.stop();
  runner.flush();
  CHECK(program.starts == 1);
  CHECK(program.stops == 1);
  CHECK(program.parameter_at_start == 3.0);
  REQUIRE(!samples.empty());
  auto offset = std::size_t{};
  for (const auto& signal : signals) {
    if (signal.name.str() == "output") {
      double value{};
      std::memcpy(&value, samples.back().data() + offset, sizeof(value));
      CHECK(value == 6.0);
    }
    offset += length(signal.type) * signal.num_elements;
  }
  runner.start();
  REQUIRE(waitFor([&] { return program.starts.load() == 2; }));
  runner.stop();
  CHECK(program.stops == 2);
}

TEST_CASE("Runner cleans up and reports control failures", "[qmotor]") {
  auto program = TestProgram{};
  auto runner = grape::qmotor::Runner(program, {}, [](auto, auto) {});

  SECTION("start failure") {
    program.fail_start = true;
  }
  SECTION("step failure") {
    program.fail_step = true;
  }
  runner.start();
  REQUIRE(waitFor([&] { return runner.state() == grape::qmotor::Runner::State::Fault; }));
  CHECK(program.stops == 1);
  CHECK_THROWS_AS(runner.start(), std::logic_error);
  CHECK_THROWS_AS(runner.rethrowError(), std::runtime_error);
  CHECK(runner.state() == grape::qmotor::Runner::State::Idle);
}

TEST_CASE("Runner ends timed runs and counts dropped snapshots", "[qmotor]") {
  auto program = TestProgram{};
  auto config = grape::qmotor::Runner::Config{};
  config.interval = 1ms;
  config.duration = 20ms;
  config.buffers.snap_buffer_capacity = 1;
  auto runner = grape::qmotor::Runner(program, config, [](auto, auto) {});
  runner.start();
  REQUIRE(waitFor([&] { return runner.state() == grape::qmotor::Runner::State::Idle; }));
  CHECK(program.stops == 1);
  CHECK(runner.state() == grape::qmotor::Runner::State::Idle);
  CHECK(runner.droppedSnapshots() > 0);
}

TEST_CASE("Runner reports cleanup failure", "[qmotor]") {
  auto program = TestProgram{};
  program.fail_stop = true;
  auto runner = grape::qmotor::Runner(program, {}, [](auto, auto) {});
  runner.start();
  REQUIRE(waitFor([&] { return program.steps.load() > 0; }));
  runner.stop();
  CHECK(runner.state() == grape::qmotor::Runner::State::Fault);
  CHECK_THROWS_AS(runner.rethrowError(), std::runtime_error);
}

TEST_CASE("Runner rejects duplicate and reserved signal names", "[qmotor]") {
  struct InvalidProgram : TestProgram {
    void pin(grape::probe::PinConfig& pins) override {
      pins.pin("time", output, grape::probe::Signal::Role::Watch);
    }
  };
  auto program = InvalidProgram{};
  CHECK_THROWS_AS(grape::qmotor::Runner(program, {}, [](auto, auto) {}), std::invalid_argument);
}

TEST_CASE("Runner configuration is loaded from a script", "[qmotor]") {
  auto config = grape::qmotor::Runner::Config{};
  const auto valid = grape::script::ConfigScript(std::string{
      "interval_us=500; duration_us=200000; snapshot_capacity=30; update_capacity=4" });
  config.configure(valid.table());
  CHECK(config.interval == 500us);
  CHECK(config.duration == 200ms);
  CHECK(config.buffers.snap_buffer_capacity == 30);
  const auto invalid = grape::script::ConfigScript(std::string{
      "interval_us=0; duration_us=0; snapshot_capacity=30; update_capacity=4" });
  CHECK_THROWS_AS(config.configure(invalid.table()), std::invalid_argument);
  CHECK(config.interval == 500us);
}

}  // namespace
