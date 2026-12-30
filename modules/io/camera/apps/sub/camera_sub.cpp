//=================================================================================================
// Copyright (C) 2025 GRAPE Contributors
//=================================================================================================

#include <atomic>
#include <chrono>
#include <compare>
#include <csignal>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_scancode.h>

#include "grape/camera/decompressor.h"
#include "grape/camera/display.h"
#include "grape/camera/image_frame.h"
#include "grape/conio/program_options.h"
#include "grape/exception.h"
#include "grape/ipc/config.h"
#include "grape/ipc/entity_id.h"
#include "grape/ipc/match.h"
#include "grape/ipc/qos.h"
#include "grape/ipc/raw_subscriber.h"
#include "grape/ipc/session.h"
#include "grape/log/config.h"
#include "grape/log/record.h"
#include "grape/log/severity.h"
#include "grape/log/sinks/console_sink.h"
#include "grape/log/syslog.h"
#include "grape/utils/enums.h"
#include "grape/utils/file_system.h"
#include "grape/wall_clock.h"

//-------------------------------------------------------------------------------------------------
// Demonstrates using SDL3 to display camera frames acquired by the corresponding publisher appln.
//-------------------------------------------------------------------------------------------------

namespace grape::camera {

namespace {
//=================================================================================================
/// Encapsulates processing pipeline: [subscribe] -> [decompress] -> [display]
class Subscriber {
public:
  explicit Subscriber(const std::string& topic);

  void update();
  void saveImage();
  void toggleTimestamp();

private:
  void onReceivedSample(const ipc::Sample& sample);
  void onDecompressedFrame(const ImageFrame& frame);
  void onPublisherMatch(const ipc::Match& match);

  std::mutex mutex_;
  std::vector<std::byte> latest_;   //!< Last received sample. Replaced if not consumed in time
  std::vector<std::byte> current_;  //!< Sample being processed
  bool save_snapshot_ = false;
  Display display_;
  Decompressor decompressor_;
  ipc::RawSubscriber subscriber_;
};

//-------------------------------------------------------------------------------------------------
Subscriber::Subscriber(const std::string& topic)
  : decompressor_([this](const auto& frame) { onDecompressedFrame(frame); })
  , subscriber_(
        topic, ipc::QoS::Reliable, [this](const auto& sample) { onReceivedSample(sample); },
        [this](const auto& match) { onPublisherMatch(match); }) {
}

//-------------------------------------------------------------------------------------------------
void Subscriber::onReceivedSample(const ipc::Sample& sample) {
  auto is_consumed = false;
  {
    const auto lock = std::unique_lock{ mutex_ };
    is_consumed = latest_.empty();
    latest_.assign(sample.data.begin(), sample.data.end());
  }
  if (is_consumed) {  // otherwise, main loop has been notified already
    auto event = SDL_Event{ .type = SDL_EVENT_USER };
    std::ignore = SDL_PushEvent(&event);
  }
}

//-------------------------------------------------------------------------------------------------
void Subscriber::update() {
  {
    const auto lock = std::unique_lock{ mutex_ };
    std::swap(latest_, current_);
  }
  if (current_.empty()) {
    return;
  }
  if (not decompressor_.decompress(current_)) {
    syslog::Error("Decompression failed!");
  }
  current_.clear();
}

//-------------------------------------------------------------------------------------------------
void Subscriber::onDecompressedFrame(const ImageFrame& frame) {
  static auto last_image_ts = WallClock::TimePoint{};
  const auto image_ts = frame.header.timestamp;
  if (image_ts > last_image_ts) {
    last_image_ts = image_ts;
    display_.render(frame);

    if (save_snapshot_) {
      save_snapshot_ = false;
      const auto fname = std::format("snapshot_{:%FT%T}.bmp", WallClock::now());
      std::ignore = grape::camera::save(frame, fname);
    }
  }
}

//-------------------------------------------------------------------------------------------------
void Subscriber::onPublisherMatch(const ipc::Match& match) {
  (void)this;
  syslog::Note("{} (entity: {})", toString(match.status), toString(match.remote_entity));
}

//-------------------------------------------------------------------------------------------------
void Subscriber::saveImage() {
  save_snapshot_ = true;
}

//-------------------------------------------------------------------------------------------------
void Subscriber::toggleTimestamp() {
  static bool en_ts = false;
  en_ts = !en_ts;
  display_.showTimestamp(en_ts);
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
    const auto default_topic = grape::utils::getHostName() + "/camera";
    const auto args = grape::conio::ProgramDescription("Camera viewer application")
                          .declareOption<std::string>("topic", "image stream topic", default_topic)
                          .declareOption<std::string>("log_level", "Log severity level", "Info")
                          .parse(argc, argv);

    const auto& maybe_log_level =
        grape::enums::cast<grape::log::Severity>(args.get<std::string>("log_level"));
    const auto log_level = maybe_log_level ? maybe_log_level.value() : grape::log::Severity::Debug;

    setupSignalHandling();
    setupLogging(log_level);
    setupIpc();

    if (not SDL_Init(SDL_INIT_VIDEO)) {
      grape::syslog::Critical("SDL_Init failed: {}", SDL_GetError());
      return EXIT_FAILURE;
    }

    const auto topic = args.get<std::string>("topic");
    grape::syslog::Note("Subscribing to images on topic: '{}'", topic);

    auto subscriber = std::make_unique<grape::camera::Subscriber>(topic);

    // Main event loop. Samples wake it up. Timeout is for noticing exit signals
    static constexpr auto EVENT_WAIT_TIMEOUT_MS = 100;
    SDL_Event event;
    while (not s_exit) {
      for (auto pending = SDL_WaitEventTimeout(&event, EVENT_WAIT_TIMEOUT_MS); pending;
           pending = SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_QUIT) {
          s_exit = true;
        }

        if (event.type == SDL_EVENT_KEY_DOWN) {
          if (event.key.scancode == SDL_SCANCODE_S) {
            subscriber->saveImage();
          }
          if (event.key.scancode == SDL_SCANCODE_T) {
            subscriber->toggleTimestamp();
          }
        }
      }
      subscriber->update();
    }
    subscriber.reset();
    SDL_Quit();
    grape::syslog::Info("Quit!");
    return EXIT_SUCCESS;
  } catch (...) {
    grape::Exception::print();
    return EXIT_FAILURE;
  }
}
