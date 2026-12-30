//=================================================================================================
// Copyright (C) 2025 GRAPE Contributors
//=================================================================================================

#include "grape/camera/camera.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <SDL3/SDL_camera.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_pixels.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_surface.h>

#include "capture_clock.h"
#include "frame_check.h"
#include "grape/compiler_attributes.h"
#include "grape/exception.h"
#include "grape/log/syslog.h"
#include "grape/wall_clock.h"

namespace {

//-------------------------------------------------------------------------------------------------
/// SDL returns null for strings that are not available
auto toString(const char* text GRAPE_LIFETIMEBOUND) -> std::string_view {
  return (text != nullptr) ? text : "unknown";
}

//-------------------------------------------------------------------------------------------------
auto enumerateCameraDrivers() -> std::vector<std::string> {
  const auto num_drivers = SDL_GetNumCameraDrivers();
  std::vector<std::string> drivers;
  drivers.reserve(static_cast<std::size_t>(num_drivers));
  for (int i = 0; i < num_drivers; ++i) {
    drivers.emplace_back(toString(SDL_GetCameraDriver(i)));
  }
  return drivers;
}

//-------------------------------------------------------------------------------------------------
auto supportedSpecs(SDL_CameraID id) -> std::vector<SDL_CameraSpec> {
  auto count = 0;
  auto** specs = SDL_GetCameraSupportedFormats(id, &count);
  if (specs == nullptr) {
    grape::syslog::Warn("Unable to get camera specs: {}", SDL_GetError());
    return {};
  }
  auto result = std::vector<SDL_CameraSpec>{};
  result.reserve(static_cast<std::size_t>(count));
  for (const auto* sp : std::span{ specs, static_cast<std::size_t>(count) }) {
    result.push_back(*sp);
  }
  // NOLINTNEXTLINE(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory,bugprone-multi-level-implicit-pointer-conversion)
  SDL_free(specs);
  return result;
}

//-------------------------------------------------------------------------------------------------
auto framesPerSecond(const SDL_CameraSpec& spec) -> int {
  return (spec.framerate_denominator != 0) ?
             (spec.framerate_numerator / spec.framerate_denominator) :
             0;
}

//-------------------------------------------------------------------------------------------------
auto toString(const SDL_CameraSpec& spec) -> std::string {
  return std::format("{}x{}, {} FPS, {}", spec.width, spec.height, framesPerSecond(spec),
                     toString(SDL_GetPixelFormatName(spec.format)));
}

}  // namespace

namespace grape::camera {

struct Camera::Impl {
  void openCamera(SDL_CameraID id);
  std::unique_ptr<SDL_Camera, void (*)(SDL_Camera*)> camera{ nullptr, SDL_CloseCamera };
  Camera::Callback callback;
  CaptureClock clock;
  bool is_capturing{ false };
};

//-------------------------------------------------------------------------------------------------
void Camera::Impl::openCamera(SDL_CameraID id) {
  // choose the highest horizontal resolution and frames/sec
  const auto specs = supportedSpecs(id);
  const auto best = std::ranges::max_element(
      specs, {}, [](const auto& spec) { return spec.width * framesPerSecond(spec); });
  const auto* spec = (best != specs.end()) ? &*best : nullptr;  // SDL chooses if null
  syslog::Info("Requesting {}", (spec != nullptr) ? toString(*spec) : "default spec");
  camera.reset(SDL_OpenCamera(id, spec));
  if (camera == nullptr) {
    panic(std::format("Unable to open camera: {}", SDL_GetError()));
  }
}

//-------------------------------------------------------------------------------------------------
Camera::Camera(const Config& config, Callback&& image_callback) : impl_(std::make_unique<Impl>()) {
  impl_->callback = std::move(image_callback);
  syslog::Info("Available camera drivers: {}", enumerateCameraDrivers());
  syslog::Info("Using camera driver: {}", toString(SDL_GetCurrentCameraDriver()));

  auto camera_count = 0;
  // NOLINTNEXTLINE(cppcoreguidelines-owning-memory,cppcoreguidelines-no-malloc)
  const auto camera_ids_deleter = [](SDL_CameraID* ptr) { SDL_free(ptr); };
  const auto cameras_ids = std::unique_ptr<SDL_CameraID, decltype(camera_ids_deleter)>(
      SDL_GetCameras(&camera_count), camera_ids_deleter);
  if ((cameras_ids == nullptr) or (camera_count == 0)) {
    panic(std::format("No cameras enumerated: {}", SDL_GetError()));
  }

  syslog::Info("Found {} camera{}", camera_count, camera_count > 1 ? "s" : "");
  auto chosen = SDL_CameraID{ 0 };
  const auto ids = std::span{ cameras_ids.get(), static_cast<std::size_t>(camera_count) };
  for (const auto id : ids) {
    const auto name = toString(SDL_GetCameraName(id));
    syslog::Info("[{}] {}. Supported specs:", id, name);
    for (const auto& spec : supportedSpecs(id)) {
      syslog::Info("  {}", toString(spec));
    }
    if ((chosen == 0) and name.contains(config.camera_name_hint)) {
      chosen = id;
    }
  }
  if (chosen == 0) {
    syslog::Warn("No camera matching '{}'. Will open first camera", config.camera_name_hint);
    chosen = ids.front();
  }

  syslog::Note("Opening camera [{}] {}", chosen, toString(SDL_GetCameraName(chosen)));
  impl_->openCamera(chosen);
}

//-------------------------------------------------------------------------------------------------
Camera::~Camera() = default;

//-------------------------------------------------------------------------------------------------
void Camera::acquire() {
  auto* camera = impl_->camera.get();
  const auto release = [camera](SDL_Surface* surf) { SDL_ReleaseCameraFrame(camera, surf); };
  auto sdl_frame = std::unique_ptr<SDL_Surface, decltype(release)>(nullptr, release);
  auto timestamp_ns = std::uint64_t{};

  // SDL returns the oldest frame first. Skip to the newest
  auto next_timestamp_ns = std::uint64_t{};
  while (auto* next = SDL_AcquireCameraFrame(camera, &next_timestamp_ns)) {
    sdl_frame.reset(next);
    timestamp_ns = next_timestamp_ns;
  }
  if (sdl_frame == nullptr) {
    return;  // No frame available, but continue
  }
  const auto timestamp = impl_->clock.toWallTime(
      std::chrono::nanoseconds{ timestamp_ns }, std::chrono::steady_clock::now().time_since_epoch(),
      WallClock::now());

  if (not impl_->is_capturing) {
    impl_->is_capturing = true;
    auto spec = SDL_CameraSpec{};
    if (SDL_GetCameraFormat(camera, &spec)) {
      syslog::Note("Capturing at {}", toString(spec));
    }
  }

  const auto header = ImageFrame::Header{
    .timestamp = timestamp,
    .bytes_pitch = static_cast<std::uint32_t>(sdl_frame->pitch),
    .image_spec = { .size = { .width = static_cast<std::uint16_t>(sdl_frame->w),
                              .height = static_cast<std::uint16_t>(sdl_frame->h), },
                    .pixel_format = static_cast<std::uint32_t>(sdl_frame->format), },
  };
  syslog::Debug("stride: {}, width: {}, height: {}", sdl_frame->pitch, sdl_frame->w, sdl_frame->h);

  impl_->callback({
      .header = header,
      .pixels = { static_cast<std::byte*>(sdl_frame->pixels), pixelBytes(header) },
  });
}

}  // namespace grape::camera
