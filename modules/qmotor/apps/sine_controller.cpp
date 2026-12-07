//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <numbers>
#include <print>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>

#include "grape/exception.h"
#include "grape/ipc/config.h"
#include "grape/ipc/raw_publisher.h"
#include "grape/ipc/raw_subscriber.h"
#include "grape/ipc/session.h"
#include "grape/ipc/topic.h"
#include "grape/qmotor/control_program.h"
#include "grape/realtime/mpsc_queue.h"
#include "grape/script/script.h"
#include "wire.h"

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
  void start() override {}
  auto process(double elapsed_seconds) -> bool override {
    sine_ = amplitude_ * std::sin(2.0 * std::numbers::pi * frequency_ * elapsed_seconds);
    return true;
  }
  void stop() override {}

private:
  double amplitude_{};
  double frequency_{};
  double sine_{};
};

struct Endpoints {
  std::string prefix;

  [[nodiscard]] auto topic(std::string_view suffix) const -> std::string {
    return std::format("{}/{}", prefix, suffix);
  }
};

auto ipcScope(const grape::script::ConfigTable& config) -> grape::ipc::Config::Scope {
  const auto scope = config.readOrThrow<std::string>("scope");
  if (scope == "host") {
    return grape::ipc::Config::Scope::Host;
  }
  if (scope == "network") {
    return grape::ipc::Config::Scope::Network;
  }
  grape::panic("IPC scope must be 'host' or 'network'");
}

auto publish(const grape::ipc::RawPublisher& publisher,
             std::span<const std::byte> bytes) -> void {
  const auto status = publisher.publish(bytes);
  if (not status) {
    std::println(stderr, "qmotor IPC publish failed: {}", grape::ipc::toString(status.error()));
  }
}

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
    const auto root = script.table();
    const auto control_result = root.read<grape::script::ConfigTable>("control");
    const auto sine_result = root.read<grape::script::ConfigTable>("sine");
    const auto ipc_result = root.read<grape::script::ConfigTable>("ipc");
    if (not control_result || not sine_result || not ipc_result) {
      grape::panic("Configuration must contain control, sine and ipc tables");
    }

    auto runner_config = grape::qmotor::Runner::Config{};
    runner_config.configure(*control_result);
    auto program = Sine{};
    program.configure(*sine_result);

    const auto endpoints = Endpoints{
      .prefix = ipc_result->readOrThrow<std::string>("prefix"),
    };
    const auto disconnect_policy =
        control_result->readOrThrow<std::string>("disconnect_policy");
    const auto stop_on_disconnect = disconnect_policy == "stop";
    if (endpoints.prefix.empty() ||
        (disconnect_policy != "stop" && disconnect_policy != "continue")) {
      grape::panic("IPC prefix must be set and disconnect_policy must be 'stop' or 'continue'");
    }

    grape::ipc::init(grape::ipc::Config{
      .name = endpoints.prefix,
      .scope = ipcScope(*ipc_result),
    });

    auto telemetry_publisher = grape::ipc::RawPublisher(
        { .name = endpoints.topic("telemetry"), .type_name = "qmotor_snapshot_v1" });
    auto metadata_publisher = grape::ipc::RawPublisher(
        { .name = endpoints.topic("metadata"), .type_name = "qmotor_metadata_v1" });
    auto commands = grape::realtime::MPSCQueue<grape::qmotor::wire::ControlMessage>(64);
    auto command_subscriber = grape::ipc::RawSubscriber(
        { .name = endpoints.topic("command"), .type_name = "qmotor_command_v1" },
        grape::ipc::QoS::BestEffort,
        [&commands](const grape::ipc::Sample& sample) {
          try {
            auto command = grape::qmotor::wire::ControlMessage{};
            if (not grape::qmotor::wire::decode(sample.data, command) ||
                not commands.tryPush(std::move(command))) {
              std::println(stderr, "Dropped invalid or excess qmotor command");
            }
          } catch (const std::exception& error) {
            std::println(stderr, "Could not decode qmotor command: {}", error.what());
          }
        });

    auto sequence = std::uint64_t{};
    auto runner = grape::qmotor::Runner(
        program, runner_config,
        [&telemetry_publisher, &sequence](std::span<const grape::probe::Signal> signals,
                                          std::span<const std::byte> frame) {
          auto snapshot = grape::qmotor::wire::Snapshot{
            .sequence = ++sequence,
            .time = 0.0,
            .values = {},
          };
          auto offset = std::size_t{};
          for (const auto& signal : signals) {
            const auto element_size = grape::probe::length(signal.type);
            const auto size = element_size * signal.num_elements;
            if (offset > frame.size_bytes() || size > frame.size_bytes() - offset) {
              std::println(stderr, "Invalid qmotor snapshot layout");
              return;
            }
            if (signal.role == grape::probe::Signal::Role::Timestamp) {
              snapshot.time = grape::qmotor::wire::readNumber(
                  signal.type, frame.subspan(offset, element_size));
            }
            for (auto index = 0UZ; index < signal.num_elements; ++index) {
              snapshot.values.push_back(grape::qmotor::wire::readNumber(
                  signal.type, frame.subspan(offset + (index * element_size), element_size)));
            }
            offset += size;
          }
          if (offset != frame.size_bytes()) {
            std::println(stderr, "Invalid qmotor snapshot size");
            return;
          }
          const auto encoded = grape::qmotor::wire::encode(snapshot);
          if (encoded) {
            publish(telemetry_publisher, *encoded);
          } else {
            std::println(stderr, "qmotor telemetry encode failed: {}", encoded.error());
          }
        });

    const auto auto_start = control_result->readOrThrow<bool>("auto_start");
    if (auto_start) {
      runner.start();
    }

    auto metadata = grape::qmotor::wire::Metadata{
      .program = "sine",
      .signals = {},
    };
    for (const auto& signal : runner.signals()) {
      metadata.signals.push_back({
        .name = std::string(signal.name.str()),
        .type = signal.type,
        .role = signal.role,
        .elements = static_cast<std::uint32_t>(signal.num_elements),
      });
    }

    auto previously_connected = false;
    auto next_metadata = std::chrono::steady_clock::now();
    while (not s_stop.test() && grape::ipc::ok()) {
      while (auto command = commands.tryPop()) {
        try {
          switch (command->command) {
            case grape::qmotor::wire::Command::Start:
              runner.start();
              break;
            case grape::qmotor::wire::Command::Stop:
              runner.stop();
              break;
            case grape::qmotor::wire::Command::SetDouble: {
              const auto result = runner.set(command->name, command->value);
              if (result != grape::probe::Controller::Error::None) {
                std::println(stderr, "Could not set '{}': {}", command->name,
                             grape::probe::toString(result));
              }
              break;
            }
          }
        } catch (const std::exception& error) {
          std::println(stderr, "qmotor command failed: {}", error.what());
        }
      }

      const auto now = std::chrono::steady_clock::now();
      const auto connected = telemetry_publisher.subscriberCount() != 0;
      if (connected && !previously_connected) {
        std::println("Monitor connected");
      } else if (not connected && previously_connected) {
        std::println("Monitor disconnected");
        if (stop_on_disconnect) {
          runner.stop();
          std::println("Stopped control run due to disconnect policy");
        }
      }
      previously_connected = connected;

      runner.flush();
      if (runner.state() == grape::qmotor::Runner::State::Fault) {
        try {
          runner.rethrowError();
        } catch (const std::exception& error) {
          std::println(stderr, "Control program fault: {}", error.what());
        }
      }

      if (now >= next_metadata) {
        metadata.state = static_cast<std::uint8_t>(runner.state());
        metadata.dropped_snapshots = runner.droppedSnapshots();
        const auto encoded = grape::qmotor::wire::encode(metadata);
        if (encoded) {
          publish(metadata_publisher, *encoded);
        } else {
          std::println(stderr, "qmotor metadata encode failed: {}", encoded.error());
        }
        next_metadata = now + std::chrono::milliseconds{ 250 };
      }
      std::this_thread::sleep_for(std::chrono::milliseconds{ 10 });
    }

    runner.stop();
    runner.flush();
    runner.rethrowError();
    return EXIT_SUCCESS;
  } catch (...) {
    grape::Exception::print();
    return EXIT_FAILURE;
  }
}
