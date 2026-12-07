//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <format>
#include <map>
#include <memory>
#include <mutex>
#include <print>
#include <ranges>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <SDL3/SDL.h>
#include <imgui/backends/imgui_impl_sdl3.h>
#include <imgui/backends/imgui_impl_sdlrenderer3.h>
#include <imgui/imgui.h>

#include "grape/exception.h"
#include "grape/ipc/config.h"
#include "grape/ipc/raw_publisher.h"
#include "grape/ipc/raw_subscriber.h"
#include "grape/ipc/session.h"
#include "grape/ipc/topic.h"
#include "grape/plot/trace.h"
#include "grape/plot/window.h"
#include "grape/script/script.h"
#include "wire.h"

namespace {

using Clock = std::chrono::steady_clock;

struct SharedState {
  std::mutex mutex;
  grape::qmotor::wire::Metadata metadata;
  bool has_metadata{};
  std::deque<grape::qmotor::wire::Snapshot> snapshots;
  Clock::time_point last_metadata{};
  Clock::time_point last_snapshot{};
  std::uint64_t dropped_frames{};
};

struct GuiResources {
  SDL_Window* window{};
  SDL_Renderer* renderer{};
  bool context{};
  bool platform_backend{};
  bool renderer_backend{};

  ~GuiResources() {
    if (renderer_backend) {
      ImGui_ImplSDLRenderer3_Shutdown();
    }
    if (platform_backend) {
      ImGui_ImplSDL3_Shutdown();
    }
    if (context) {
      ImGui::DestroyContext();
    }
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
  }
};

auto topicName(std::string_view prefix, std::string_view suffix) -> std::string {
  return std::format("{}/{}", prefix, suffix);
}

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

auto send(const grape::ipc::RawPublisher& publisher,
          const grape::qmotor::wire::ControlMessage& command) -> std::string {
  const auto encoded = grape::qmotor::wire::encode(command);
  if (not encoded) {
    return encoded.error();
  }
  const auto result = publisher.publish(*encoded);
  if (not result) {
    return std::string(grape::ipc::toString(result.error()));
  }
  return {};
}

}  // namespace

auto main(int argc, const char* argv[]) -> int {
  if (argc != 2) {
    std::println(stderr, "Usage: {} <configuration.lua>", argv[0]);
    return EXIT_FAILURE;
  }

  try {
    const auto script = grape::script::ConfigScript(std::filesystem::path{ argv[1] });
    const auto root = script.table();
    const auto ipc_result = root.read<grape::script::ConfigTable>("ipc");
    if (not ipc_result) {
      grape::panic("Configuration must contain an ipc table");
    }
    const auto prefix = ipc_result->readOrThrow<std::string>("prefix");
    if (prefix.empty()) {
      grape::panic("IPC prefix must not be empty");
    }
    grape::ipc::init(grape::ipc::Config{
      .name = prefix,
      .scope = ipcScope(*ipc_result),
    });

    auto shared = std::make_shared<SharedState>();
    auto metadata_subscriber = grape::ipc::RawSubscriber(
        { .name = topicName(prefix, "metadata"), .type_name = "qmotor_metadata_v1" },
        grape::ipc::QoS::BestEffort,
        [shared](const grape::ipc::Sample& sample) {
          try {
            auto metadata = grape::qmotor::wire::Metadata{};
            if (not grape::qmotor::wire::decode(sample.data, metadata)) {
              std::println(stderr, "Received invalid qmotor metadata");
              return;
            }
            std::lock_guard lock(shared->mutex);
            shared->metadata = std::move(metadata);
            shared->has_metadata = true;
            shared->last_metadata = Clock::now();
          } catch (const std::exception& error) {
            std::println(stderr, "Could not decode qmotor metadata: {}", error.what());
          }
        });
    auto telemetry_subscriber = grape::ipc::RawSubscriber(
        { .name = topicName(prefix, "telemetry"), .type_name = "qmotor_snapshot_v1" },
        grape::ipc::QoS::BestEffort,
        [shared](const grape::ipc::Sample& sample) {
          try {
            auto snapshot = grape::qmotor::wire::Snapshot{};
            if (not grape::qmotor::wire::decode(sample.data, snapshot)) {
              std::println(stderr, "Received invalid qmotor telemetry");
              return;
            }
            std::lock_guard lock(shared->mutex);
            shared->last_snapshot = Clock::now();
            if (shared->snapshots.size() == 2048) {
              shared->snapshots.pop_front();
              ++shared->dropped_frames;
            }
            shared->snapshots.push_back(std::move(snapshot));
          } catch (const std::exception& error) {
            std::println(stderr, "Could not decode qmotor telemetry: {}", error.what());
          }
        });
    auto command_publisher = grape::ipc::RawPublisher(
        { .name = topicName(prefix, "command"), .type_name = "qmotor_command_v1" });

    if (not SDL_Init(SDL_INIT_VIDEO)) {
      grape::panic(std::format("SDL_Init: {}", SDL_GetError()));
    }
    struct SDLGuard {
      ~SDLGuard() {
        SDL_Quit();
      }
    };
    const auto sdl_guard = SDLGuard{};
    auto plot = grape::plot::Window(960, 600, "QMotor telemetry");

    auto gui = GuiResources{};
    gui.window = SDL_CreateWindow("QMotor monitor", 640, 720, SDL_WINDOW_RESIZABLE);
    if (gui.window == nullptr) {
      grape::panic(std::format("SDL_CreateWindow: {}", SDL_GetError()));
    }
    gui.renderer = SDL_CreateRenderer(gui.window, nullptr);
    if (gui.renderer == nullptr) {
      grape::panic(std::format("SDL_CreateRenderer: {}", SDL_GetError()));
    }
    std::ignore = SDL_SetRenderVSync(gui.renderer, 1);
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    gui.context = true;
    ImGui::StyleColorsDark();
    if (not ImGui_ImplSDL3_InitForSDLRenderer(gui.window, gui.renderer)) {
      grape::panic("Could not initialise ImGui SDL3 backend");
    }
    gui.platform_backend = true;
    if (not ImGui_ImplSDLRenderer3_Init(gui.renderer)) {
      grape::panic("Could not initialise ImGui SDL renderer backend");
    }
    gui.renderer_backend = true;

    auto gui_open = true;
    const auto gui_window_id = SDL_GetWindowID(gui.window);
    plot.setEventHandler([&](const SDL_Event& event) {
      ImGui_ImplSDL3_ProcessEvent(&event);
      if (event.type == SDL_EVENT_QUIT ||
          (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
           event.window.windowID == gui_window_id)) {
        gui_open = false;
      }
    });

    auto traces = std::map<std::string, grape::plot::Trace*>{};
    auto visibility = std::map<std::string, bool>{};
    auto controls = std::map<std::string, double>{};
    auto ui_status = std::string{};
    auto plot_open = true;

    while (gui_open && grape::ipc::ok()) {
      plot_open = plot.processEvents() && plot_open;

      auto metadata = grape::qmotor::wire::Metadata{};
      auto snapshots = std::deque<grape::qmotor::wire::Snapshot>{};
      auto last_metadata = Clock::time_point{};
      auto last_snapshot = Clock::time_point{};
      auto dropped_frames = std::uint64_t{};
      auto has_metadata = false;
      {
        std::lock_guard lock(shared->mutex);
        metadata = shared->metadata;
        has_metadata = shared->has_metadata;
        last_metadata = shared->last_metadata;
        last_snapshot = shared->last_snapshot;
        dropped_frames = shared->dropped_frames;
        snapshots.swap(shared->snapshots);
      }

      if (has_metadata) {
        auto trace_count = std::size_t{};
        for (const auto& signal : metadata.signals) {
          if (signal.role != grape::probe::Signal::Role::Watch) {
            continue;
          }
          for (auto index = 0U; index < signal.elements; ++index) {
            if (trace_count++ >= 64) {
              continue;
            }
            auto name = signal.name;
            if (signal.elements > 1) {
              name += std::format("[{}]", index);
            }
            if (not traces.contains(name)) {
              traces.emplace(name, &plot.createTrace(name));
              visibility.emplace(name, true);
            }
          }
        }
      }

      for (const auto& snapshot : snapshots) {
        auto expected_values = std::size_t{};
        for (const auto& signal : metadata.signals) {
          expected_values += signal.elements;
        }
        if (not has_metadata || not std::isfinite(snapshot.time) ||
            snapshot.values.size() != expected_values) {
          continue;
        }
        auto value_offset = std::size_t{};
        auto trace_count = std::size_t{};
        for (const auto& signal : metadata.signals) {
          const auto role = signal.role;
          for (auto index = 0U; index < signal.elements; ++index) {
            if (value_offset >= snapshot.values.size()) {
              break;
            }
            if (role == grape::probe::Signal::Role::Control && signal.type ==
                    grape::probe::TypeId::Float64 && signal.elements == 1) {
              controls[signal.name] = snapshot.values[value_offset];
            }
            if (role == grape::probe::Signal::Role::Watch && trace_count < 64) {
              auto name = signal.name;
              if (signal.elements > 1) {
                name += std::format("[{}]", index);
              }
              const auto trace = traces.find(name);
              if (trace != traces.end() && visibility.at(name)) {
                trace->second->addData({ .x = snapshot.time, .y = snapshot.values[value_offset] });
              }
              ++trace_count;
            }
            ++value_offset;
          }
        }
      }

      const auto now = Clock::now();
      const auto connected = last_metadata != Clock::time_point{} &&
                             now - last_metadata < std::chrono::seconds{ 2 };
      const auto streaming = last_snapshot != Clock::time_point{} &&
                             now - last_snapshot < std::chrono::seconds{ 2 };
      ImGui_ImplSDLRenderer3_NewFrame();
      ImGui_ImplSDL3_NewFrame();
      ImGui::NewFrame();
      ImGui::SetNextWindowSize({ 600, 680 }, ImGuiCond_FirstUseEver);
      ImGui::Begin("QMotor controller");
      ImGui::Text("Endpoint: %s", prefix.c_str());
      ImGui::Text("Connection: %s", connected ? "connected" : "waiting for controller");
      ImGui::Text("Telemetry: %s", streaming ? "streaming" : "idle");
      if (has_metadata) {
        const auto state = metadata.state;
        constexpr auto STATE_NAMES = std::array{ "idle", "starting", "running", "stopping",
                                                  "fault" };
        const auto state_name = (state < STATE_NAMES.size())
                                    ? STATE_NAMES.at(static_cast<std::size_t>(state))
                                    : "unknown";
        ImGui::Text("Program: %s | State: %s", metadata.program.c_str(), state_name);
        ImGui::Text("Dropped control snapshots: %llu",
                    static_cast<unsigned long long>(metadata.dropped_snapshots));
      }
      ImGui::Text("Dropped GUI frames: %llu", static_cast<unsigned long long>(dropped_frames));

      if (ImGui::Button("Start")) {
        ui_status = send(command_publisher, {
          .command = grape::qmotor::wire::Command::Start,
          .name = {},
          .value = 0.0,
        });
      }
      ImGui::SameLine();
      if (ImGui::Button("Stop")) {
        ui_status = send(command_publisher, {
          .command = grape::qmotor::wire::Command::Stop,
          .name = {},
          .value = 0.0,
        });
      }
      ImGui::Separator();
      if (has_metadata) {
        ImGui::TextUnformatted("Control parameters");
        for (const auto& signal : metadata.signals) {
          if (signal.role != grape::probe::Signal::Role::Control ||
              signal.type != grape::probe::TypeId::Float64 || signal.elements != 1) {
            continue;
          }
          auto& value = controls[signal.name];
          ImGui::PushID(signal.name.c_str());
          if (ImGui::InputDouble(signal.name.c_str(), &value, 0.1, 1.0, "%.6f")) {
            ui_status = send(command_publisher, {
              .command = grape::qmotor::wire::Command::SetDouble,
              .name = signal.name,
              .value = value,
            });
          }
          ImGui::PopID();
        }
        ImGui::Separator();
        ImGui::TextUnformatted("Plot signals");
        for (auto& [name, visible] : visibility) {
          ImGui::Checkbox(name.c_str(), &visible);
        }
      }
      if (not ui_status.empty()) {
        ImGui::TextWrapped("%s", ui_status.c_str());
      }
      ImGui::End();

      ImGui::Render();
      SDL_SetRenderDrawColor(gui.renderer, 25, 27, 32, SDL_ALPHA_OPAQUE);
      std::ignore = SDL_RenderClear(gui.renderer);
      ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), gui.renderer);
      SDL_RenderPresent(gui.renderer);
      if (plot_open) {
        plot.render();
      }
      std::this_thread::sleep_for(std::chrono::milliseconds{ 10 });
    }
    return EXIT_SUCCESS;
  } catch (...) {
    grape::Exception::print();
    return EXIT_FAILURE;
  }
}
