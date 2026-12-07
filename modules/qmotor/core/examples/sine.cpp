//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <numbers>
#include <print>
#include <thread>

#include "grape/exception.h"
#include "grape/qmotor/control_program.h"
#include "grape/script/script.h"

namespace {

std::atomic_flag s_stop = ATOMIC_FLAG_INIT;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

void onSignal(int) {
  s_stop.test_and_set();
}

class Sine final : public grape::qmotor::ControlProgram {
public:
  void configure(const grape::script::ConfigTable& table) override {
    amplitude_ = table.readOrThrow<float>("amplitude");
    frequency_ = table.readOrThrow<float>("frequency_hz");
  }
  void pin(grape::probe::PinConfig& pins) override {
    using Role = grape::probe::Signal::Role;
    pins.pin("amplitude", amplitude_, Role::Control);
    pins.pin("frequency_hz", frequency_, Role::Control);
    pins.pin("sine", sine_, Role::Watch);
  }
  void start() override {
  }
  auto process(double elapsed_seconds) -> bool override {
    sine_ = amplitude_ * std::sin(2.0 * std::numbers::pi * frequency_ * elapsed_seconds);
    return true;
  }
  void stop() override {
  }

private:
  double amplitude_{};
  double frequency_{};
  double sine_{};
};

}  // namespace

auto main(int argc, const char* argv[]) -> int {
  if (argc != 2) {
    std::println(stderr, "Usage: {} <configuration.lua>", argv[0]);
    return EXIT_FAILURE;
  }
  std::ignore = std::signal(SIGINT, onSignal);
  std::ignore = std::signal(SIGTERM, onSignal);

  try {
    const auto script = grape::script::ConfigScript(std::filesystem::path{ argv[1] });
    const auto table = script.table();
    const auto control_table = table.read<grape::script::ConfigTable>("control");
    const auto sine_table = table.read<grape::script::ConfigTable>("sine");
    if (!control_table || !sine_table) {
      grape::panic("Configuration must contain control and sine tables");
    }
    auto config = grape::qmotor::Runner::Config{};
    config.configure(*control_table);
    auto sine = Sine{};
    sine.configure(*sine_table);
    auto runner = grape::qmotor::Runner(
        sine, config, [](std::span<const grape::probe::Signal> signals,
                         std::span<const std::byte> data) {
          std::size_t offset = 0;
          for (const auto& signal : signals) {
            if (signal.name.str() == "sine") {
              double value{};
              std::memcpy(&value, data.data() + offset, sizeof(value));
              std::println("sine: {}", value);
            }
            offset += length(signal.type) * signal.num_elements;
          }
        });
    runner.start();
    using State = grape::qmotor::Runner::State;
    while (!s_stop.test() && runner.state() != State::Idle && runner.state() != State::Fault) {
      runner.flush();
      std::this_thread::sleep_for(std::chrono::milliseconds{ 100 });
    }
    runner.stop();
    runner.flush();
    runner.rethrowError();
    if (runner.droppedSnapshots() != 0) {
      std::println(stderr, "Dropped {} snapshots", runner.droppedSnapshots());
      return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
  } catch (...) {
    grape::Exception::print();
    return EXIT_FAILURE;
  }
}
