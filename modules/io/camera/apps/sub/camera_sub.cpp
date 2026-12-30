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
#include <cstring>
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
#include "grape/mpscq.h"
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

  std::atomic_bool mark_queue_for_deletion_ = false;
  std::unique_ptr<MPSCQueue> queue_;
  Display display_;
  Decompressor decompressor_;
  ipc::RawSubscriber subscriber_;
  std::atomic_bool save_snapshot_ = false;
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
  if (mark_queue_for_deletion_) {
    // Queue is in the process of being deleted. Drop incoming samples until it is reset
    return;
  }

  // create queue on first sample
  static constexpr auto SAMPLE_SIZE_OFFSET = sizeof(std::size_t);
  if (not queue_) {
    static constexpr auto NUM_SAMPLES = 10U;
    const auto max_sample_size = sample.data.size_bytes() * 2U;
    const auto queue_config = MPSCQueue::Config{
      .frame_length = SAMPLE_SIZE_OFFSET + max_sample_size,
      .num_frames = NUM_SAMPLES,
    };
    queue_ = std::make_unique<MPSCQueue>(queue_config);
    syslog::Note("Queue created: {} samples, {} bytes per sample", queue_config.num_frames,
                 queue_config.frame_length);
  }

  // define sample writer
  auto is_queue_frame_size_sufficient = true;
  const auto sample_writer = [&](std::span<std::byte> frame) {
    const auto sample_len = sample.data.size_bytes();
    is_queue_frame_size_sufficient = (frame.size_bytes() >= SAMPLE_SIZE_OFFSET + sample_len);
    if (not is_queue_frame_size_sufficient) {
      return;
    }
    std::memcpy(frame.data(), &sample_len, SAMPLE_SIZE_OFFSET);
    std::memcpy(&frame.at(SAMPLE_SIZE_OFFSET), sample.data.data(), sample_len);
  };

  // Copy sample into queue
  const auto write_succeeded = queue_->visitToWrite(sample_writer);
  if (not is_queue_frame_size_sufficient) {
    syslog::Error("Frame dropped: queue frame size insufficient");
    // Mark current queue as invalid. We can't reset and recreate queue here as the display thread
    // concurrently accesses it. Mark it as invalid here, so both threads stop interacting with it
    // until the queue is reset. In a subsequent call, this method will recreate the queue.
    mark_queue_for_deletion_ = true;
    return;
  }
  if (not write_succeeded) {
    syslog::Error("Frame dropped: queue full");
    return;
  }
}

//-------------------------------------------------------------------------------------------------
void Subscriber::update() {
  if (mark_queue_for_deletion_) {
    queue_.reset();
    mark_queue_for_deletion_ = false;
  }

  if (not queue_) {
    return;
  }

  // define frame reader
  const auto frame_reader = [&](std::span<const std::byte> data) {
    if (data.size_bytes() < sizeof(std::size_t)) {
      return;
    }
    static constexpr auto SAMPLE_SIZE_OFFSET = sizeof(std::size_t);
    std::size_t frame_len = 0;
    std::memcpy(&frame_len, data.data(), SAMPLE_SIZE_OFFSET);
    if (frame_len + SAMPLE_SIZE_OFFSET > data.size_bytes()) {
      return;
    }
    const auto frame_data = data.subspan(SAMPLE_SIZE_OFFSET, frame_len);
    if (not decompressor_.decompress(frame_data)) {
      syslog::Error("Decompression failed!");
    }
  };

  // process all pending frames
  while (queue_->visitToRead(frame_reader)) {
  }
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
                          .parse(argc, const_cast<const char**>(argv));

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

    auto subscriber = grape::camera::Subscriber(topic);

    // Main event loop
    SDL_Event event;
    while (not s_exit) {
      while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_QUIT) {
          s_exit = true;
        }

        if (event.type == SDL_EVENT_KEY_DOWN) {
          if (event.key.scancode == SDL_SCANCODE_S) {
            subscriber.saveImage();
          }
          if (event.key.scancode == SDL_SCANCODE_T) {
            subscriber.toggleTimestamp();
          }
        }
      }
      subscriber.update();
    }
    SDL_Quit();
    grape::syslog::Info("Quit!");
    return EXIT_SUCCESS;
  } catch (...) {
    grape::Exception::print();
    return EXIT_FAILURE;
  }
}
