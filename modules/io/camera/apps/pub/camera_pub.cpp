//=================================================================================================
// Copyright (C) 2025 GRAPE Contributors
//=================================================================================================

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_init.h>

#include "grape/camera/camera.h"
#include "grape/camera/compressor.h"
#include "grape/conio/program_options.h"
#include "grape/exception.h"
#include "grape/ipc/config.h"
#include "grape/ipc/entity_id.h"
#include "grape/ipc/error.h"
#include "grape/ipc/match.h"
#include "grape/ipc/raw_publisher.h"
#include "grape/ipc/session.h"
#include "grape/log/config.h"
#include "grape/log/record.h"
#include "grape/log/severity.h"
#include "grape/log/sinks/console_sink.h"
#include "grape/log/syslog.h"
#include "grape/script/script.h"
#include "grape/utils/enums.h"
#include "grape/utils/file_system.h"

//-------------------------------------------------------------------------------------------------
// Demonstrates using SDL3 camera API to acquire, reformat, compress and publish camera frames.
// Set SDL_CAMERA_DRIVER environment variable to specify a driver backend.
// Eg: SDL_CAMERA_DRIVER=v4l2 grape_camera_pub
//-------------------------------------------------------------------------------------------------

namespace grape::camera {
struct ImageFrame;
namespace {
//=================================================================================================
/// Encapsulates processing pipeline:
/// [capture] -> [compress] -> [publish]
class Publisher {
public:
  struct Config {
    std::string camera_name;
    std::string pub_topic{ "/camera" };
    std::uint16_t compression_speed{ 1 };
    static auto init(const grape::script::ConfigTable& table) -> Config;
  };

  explicit Publisher(const Config& cfg);
  void update();

private:
  void onCapturedFrame(const ImageFrame& frame);
  void onCompressedFrame(std::span<const std::byte> bytes, const Compressor::Stats& comp_stats);
  void onSubscriberMatch(const ipc::Match& match);

  ipc::RawPublisher publisher_;
  Compressor compressor_;
  std::unique_ptr<Camera> capture_;
};

//-------------------------------------------------------------------------------------------------
Publisher::Publisher(const Config& cfg)
  : publisher_({ .name = cfg.pub_topic }, [this](const auto& match) { onSubscriberMatch(match); })
  , compressor_(cfg.compression_speed,
                [this](const auto& frame, const auto& stats) { onCompressedFrame(frame, stats); })
  , capture_(std::make_unique<Camera>(Camera::Config{ .camera_name_hint = cfg.camera_name },
                                      [this](const auto& frame) { onCapturedFrame(frame); })) {
  syslog::Note("Publishing images on topic: '{}'", cfg.pub_topic);
}

//-------------------------------------------------------------------------------------------------
void Publisher::onCapturedFrame(const ImageFrame& frame) {
  if (not compressor_.compress(frame)) {
    syslog::Error("Compression failed!");
  }
}

//-------------------------------------------------------------------------------------------------
void Publisher::onCompressedFrame(std::span<const std::byte> bytes,
                                  const Compressor::Stats& stats) {
  const auto pub_result = publisher_.publish(bytes);
  if (not pub_result) {
    syslog::Error("Publish failed: {}", toString(pub_result.error()));
  }

  const auto ts = std::chrono::steady_clock::now();
  static auto last_ts = ts;
  const auto dt = ts - last_ts;
  last_ts = ts;

  const auto comp_ratio = static_cast<float>(stats.src_size) / static_cast<float>(stats.dst_size);
  syslog::Debug("dt={}, bytes={}, comp_ratio={}", dt, bytes.size_bytes(), comp_ratio);
}

//-------------------------------------------------------------------------------------------------
void Publisher::onSubscriberMatch(const ipc::Match& match) {
  (void)this;
  syslog::Note("{} (entity: {})", toString(match.status), toString(match.remote_entity));
}

//-------------------------------------------------------------------------------------------------
void Publisher::update() {
  capture_->acquire();
}

//-------------------------------------------------------------------------------------------------
auto Publisher::Config::init(const script::ConfigTable& table) -> Publisher::Config {
  return Config{
    //
    .camera_name = table.readOrThrow<std::string>("camera_name"),
    .pub_topic = table.readOrThrow<std::string>("pub_topic"),
    .compression_speed = table.readOrThrow<std::uint16_t>("compression_speed"),
  };
}
}  // namespace
}  // namespace grape::camera

namespace {
//-------------------------------------------------------------------------------------------------
struct LogFormatter {
  static auto format(const grape::log::Record& record) -> std::string {
    return std::format("[{}] [{:9s}] {}", record.timestamp, toString(record.severity),
                       record.message.cStr());
  }
};

//-------------------------------------------------------------------------------------------------
void setupLogging(grape::log::Severity sev) {
  auto log_config = grape::log::Config{};
  log_config.sink = std::make_shared<grape::log::ConsoleSink<LogFormatter>>();
  log_config.threshold = sev;
  grape::syslog::init(std::move(log_config));
}

//-------------------------------------------------------------------------------------------------
void setupIpc() {
  const auto ipc_config = grape::ipc::Config{ .scope = grape::ipc::Config::Scope::Network };
  grape::ipc::init(ipc_config);
}

//-------------------------------------------------------------------------------------------------
std::atomic_bool s_exit = false;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)
void onSignal(int /*signum*/) {
  s_exit = true;
  std::puts("\nExit signal received");
}

//-------------------------------------------------------------------------------------------------
void setupSignalHandling() {
  std::ignore = signal(SIGINT, onSignal);
  std::ignore = signal(SIGTERM, onSignal);
}
}  // namespace

//-------------------------------------------------------------------------------------------------
auto main(int argc, char* argv[]) -> int {
  try {
    // Parse command line arguments
    const auto args =
        grape::conio::ProgramDescription("Camera publisher application")
            .declareOption<std::string>("config", "Configuration file", "camera_pub/config.lua")
            .declareOption<std::string>("log_level", "Log severity level", "Info")
            .parse(argc, argv);

    const auto& maybe_log_level =
        grape::enums::cast<grape::log::Severity>(args.get<std::string>("log_level"));
    const auto log_level = maybe_log_level ? maybe_log_level.value() : grape::log::Severity::Debug;

    setupSignalHandling();
    setupLogging(log_level);
    setupIpc();

    if (not SDL_Init(SDL_INIT_CAMERA)) {
      grape::syslog::Critical("SDL_Init failed: {}", SDL_GetError());
      return EXIT_FAILURE;
    }
    const auto config_file_name = args.get<std::string>("config");
    const auto config_file_path = grape::utils::resolveFilePath(config_file_name);
    if (not config_file_path) {
      grape::syslog::Critical("Could not find config file '{}'", config_file_name);
      return EXIT_FAILURE;
    }
    grape::syslog::Note("Using config file '{}'", config_file_path.value().string());
    const auto config_script = grape::script::ConfigScript::fromFile(config_file_path.value());
    const auto config = grape::camera::Publisher::Config::init(config_script.table());

    auto publisher = std::make_unique<grape::camera::Publisher>(config);

    // Main event loop
    static constexpr auto FRAME_POLL_INTERVAL_MS = 1;
    SDL_Event event;
    while (not s_exit) {
      for (auto pending = SDL_WaitEventTimeout(&event, FRAME_POLL_INTERVAL_MS); pending;
           pending = SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_QUIT) {
          s_exit = true;
        }

        if (event.type == SDL_EVENT_CAMERA_DEVICE_DENIED) {
          grape::syslog::Error("Camera access denied!");
          return EXIT_FAILURE;
        }

        if (event.type == SDL_EVENT_CAMERA_DEVICE_APPROVED) {
          grape::syslog::Info("Camera access approved!");
        }
      }

      publisher->update();
    }
    publisher.reset();
    SDL_Quit();
    grape::syslog::Info("Quit!");
    return EXIT_SUCCESS;
  } catch (...) {
    grape::Exception::print();
    return EXIT_FAILURE;
  }
}
