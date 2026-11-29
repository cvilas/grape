//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

// Window, input handling and camera control for the splat viewer. Drawing is in renderer.cpp.
//
// Frames are drawn only when something changes. While idle, the event loop sleeps until the next
// event; the depth sorter wakes it with an event when a new draw order is ready.

#include "grape/splat/viewer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <utility>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_pixels.h>
#include <SDL3/SDL_video.h>

#include "gpu.h"
#include "grape/exception.h"
#include "renderer.h"

namespace {

using grape::splat::ExaminerCamera;
using grape::splat::Splat;
using grape::splat::Vec3;

//-------------------------------------------------------------------------------------------------
/// @return Bit mask for a mouse button index (SDL_BUTTON_LEFT, etc)
constexpr auto buttonMask(std::uint8_t button) -> SDL_MouseButtonFlags {
  return (button > 0U) ? (SDL_MouseButtonFlags{ 1U } << (button - 1U)) : 0U;
}

//-------------------------------------------------------------------------------------------------
/// @return true if any of the modifier keys in flags are set in mods
constexpr auto hasModifier(SDL_Keymod mods, SDL_Keymod flags) -> bool {
  return (static_cast<unsigned>(mods) & static_cast<unsigned>(flags)) != 0U;
}

}  // namespace

namespace grape::splat {

//=================================================================================================
struct Viewer::Impl {
  /// Navigation action selected by the mouse buttons and modifier keys held down
  enum class DragMode : std::uint8_t { None, Rotate, Pan, Dolly };

  explicit Impl(const Config& cfg);

  void setScene(std::vector<Splat> splats);
  void handleEvent(const SDL_Event& event);
  void onMouseButton(const SDL_MouseButtonEvent& event, bool down);
  void onMouseMotion(const SDL_MouseMotionEvent& event);
  void onKey(const SDL_KeyboardEvent& event);
  void render();
  void toggleFps();
  void reportFrame(std::chrono::steady_clock::time_point now);
  void updateSpin(double dt);
  [[nodiscard]] auto isSpinning() const -> bool;
  [[nodiscard]] auto isIdle() const -> bool;
  void viewAll();
  [[nodiscard]] auto pick(float px, float py) const -> std::optional<Vec3>;
  [[nodiscard]] auto windowSize() const -> std::pair<float, float>;
  [[nodiscard]] auto toNormalised(float px, float py) const -> std::pair<float, float>;
  [[nodiscard]] static auto dragMode(SDL_MouseButtonFlags buttons, SDL_Keymod mods) -> DragMode;

  static constexpr auto SPIN_TIMEOUT = std::chrono::milliseconds(100);
  static constexpr auto MIN_SPIN_RATE = 0.05F;  // rad/s
  static constexpr auto DOLLY_GAIN = 0.005F;    // per pixel of motion
  static constexpr auto WHEEL_DOLLY_FACTOR = 0.9F;
  static constexpr auto SEEK_APPROACH = 0.5F;
  static constexpr auto PICK_RADIUS_PX = 5.F;
  static constexpr auto PICK_MIN_ALPHA = std::uint8_t{ 32 };
  static constexpr auto UNPICKABLE = -1.F;
  static constexpr auto FPS_SAMPLE_INTERVAL = std::chrono::milliseconds(500);

  Config config;
  gpu::SdlVideo sdl_video;
  std::unique_ptr<SDL_Window, void (*)(SDL_Window*)> window{ nullptr, SDL_DestroyWindow };
  std::uint32_t sort_result_event{ 0 };  // SDL event pushed when a new draw order is ready
  std::unique_ptr<Renderer> renderer;
  bool dirty{ true };  // Something changed since the last frame was drawn

  std::shared_ptr<const std::vector<Vec3>> positions;  // Splat centres, for sorting and picking
  std::vector<float> pick_extents;  // Largest scale of each splat, or UNPICKABLE if too
                                    // transparent. Empty for point clouds: points are opaque with
                                    // zero scale.
  Sphere bounds;                    // Of the main subject, for view all

  ExaminerCamera camera;
  ExaminerCamera home;
  bool is_open{ true };
  bool seek_mode{ false };
  SDL_MouseButtonFlags buttons{ 0 };
  DragMode drag{ DragMode::None };
  std::chrono::steady_clock::time_point last_motion_time;
  std::chrono::steady_clock::time_point last_frame_time{ std::chrono::steady_clock::now() };
  std::chrono::steady_clock::time_point fps_sample_start;
  std::uint32_t fps_frame_count{ 0 };
  bool show_fps{ false };
  Vec3 spin_axis;
  float spin_rate{ 0.F };  // rad/s. Zero when not spinning
};

//-------------------------------------------------------------------------------------------------
/// Map mouse buttons and modifier keys to an examiner viewer action
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
auto Viewer::Impl::dragMode(SDL_MouseButtonFlags buttons, SDL_Keymod mods) -> DragMode {
  const auto left = (buttons & buttonMask(SDL_BUTTON_LEFT)) != 0U;
  const auto middle = (buttons & buttonMask(SDL_BUTTON_MIDDLE)) != 0U;
  const auto right = (buttons & buttonMask(SDL_BUTTON_RIGHT)) != 0U;
  const auto ctrl = hasModifier(mods, SDL_KMOD_CTRL);
  const auto shift = hasModifier(mods, SDL_KMOD_SHIFT);
  if (right or (left and middle) or (middle and ctrl) or (left and ctrl and shift)) {
    return DragMode::Dolly;
  }
  if (middle or (left and (ctrl or shift))) {
    return DragMode::Pan;
  }
  if (left) {
    return DragMode::Rotate;
  }
  return DragMode::None;
}

//-------------------------------------------------------------------------------------------------
Viewer::Impl::Impl(const Config& cfg) : config(cfg), camera(cfg.fov_y), home(cfg.fov_y) {
  window.reset(SDL_CreateWindow(config.title.c_str(), config.width, config.height,
                                SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY));
  if (window == nullptr) {
    panic(std::format("SDL_CreateWindow: {}", SDL_GetError()));
  }
  sort_result_event = SDL_RegisterEvents(1);
  if (sort_result_event == 0) {
    panic(std::format("SDL_RegisterEvents: {}", SDL_GetError()));
  }
  renderer = std::make_unique<Renderer>(window.get(), [type = sort_result_event] {
    auto event = SDL_Event{};
    event.type = type;
    std::ignore = SDL_PushEvent(&event);
  });
  setScene({});
}

//-------------------------------------------------------------------------------------------------
void Viewer::Impl::setScene(std::vector<Splat> splats) {
  auto centres = std::vector<Vec3>(splats.size());
  std::ranges::transform(splats, centres.begin(), &Splat::position);
  positions = std::make_shared<const std::vector<Vec3>>(std::move(centres));
  bounds = computeBounds(*positions);
  pick_extents = {};
  if (not isPointCloud(splats)) {
    pick_extents.resize(splats.size());
    std::ranges::transform(splats, pick_extents.begin(), [](const Splat& splat) {
      return (splat.color.a < PICK_MIN_ALPHA) ?
                 UNPICKABLE :
                 std::max({ splat.scale(0), splat.scale(1), splat.scale(2) });
    });
  }
  renderer->setScene(splats, positions);
  viewAll();
  home = camera;
  dirty = true;
}

//-------------------------------------------------------------------------------------------------
void Viewer::Impl::viewAll() {
  spin_rate = 0.F;
  camera.viewAll(bounds.center, (bounds.radius > 0.F) ? bounds.radius : 1.F, config.up);
}

//-------------------------------------------------------------------------------------------------
auto Viewer::Impl::windowSize() const -> std::pair<float, float> {
  auto width = 1;
  auto height = 1;
  if (not SDL_GetWindowSize(window.get(), &width, &height)) {
    return { 1.F, 1.F };
  }
  return { static_cast<float>(std::max(width, 1)), static_cast<float>(std::max(height, 1)) };
}

//-------------------------------------------------------------------------------------------------
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
auto Viewer::Impl::toNormalised(float px, float py) const -> std::pair<float, float> {
  const auto [width, height] = windowSize();
  const auto half_width = width / 2.F;
  const auto half_height = height / 2.F;
  return { (px - half_width) / half_width, (half_height - py) / half_height };
}

//-------------------------------------------------------------------------------------------------
/// Find the scene point under a pixel, for 'seek'. There is no surface to intersect, so this picks
/// the nearest reasonably opaque splat whose projected centre lies within its own size (or a few
/// pixels) of the pointer. A brute force scan is fast enough for a one-off click.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
auto Viewer::Impl::pick(float px, float py) const -> std::optional<Vec3> {
  const auto [width, height] = windowSize();
  const auto view = camera.viewMatrix();
  const auto focal = camera.focalLengthPx(height);
  const auto target_x = px - (width / 2.F);
  const auto target_y = (height / 2.F) - py;

  auto best = std::optional<Vec3>{};
  auto best_depth = std::numeric_limits<float>::max();
  for (auto i = 0UZ; i < positions->size(); ++i) {
    const auto extent = pick_extents.empty() ? 0.F : pick_extents.at(i);
    if (extent < 0.F) {
      continue;
    }
    const auto& position = positions->at(i);
    const auto pt = transformPoint(view, position);
    const auto depth = -pt(2);
    if (depth <= 0.F or depth >= best_depth) {
      continue;
    }
    const auto dx = (focal * pt(0) / depth) - target_x;
    const auto dy = (focal * pt(1) / depth) - target_y;
    const auto radius = std::max(PICK_RADIUS_PX, focal * extent / depth);
    if ((dx * dx) + (dy * dy) <= radius * radius) {
      best = position;
      best_depth = depth;
    }
  }
  return best;
}

//-------------------------------------------------------------------------------------------------
void Viewer::Impl::handleEvent(const SDL_Event& event) {
  if (event.type == sort_result_event or
      (event.type >= SDL_EVENT_WINDOW_FIRST and event.type <= SDL_EVENT_WINDOW_LAST)) {
    dirty = true;
    return;
  }
  // Pointer motion without a drag changes nothing on screen. Other input may.
  const auto is_fps_toggle = (event.type == SDL_EVENT_KEY_DOWN) and (event.key.key == SDLK_F);
  dirty = dirty or (event.type != SDL_EVENT_MOUSE_MOTION and not is_fps_toggle) or
          (drag != DragMode::None);
  switch (event.type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
      is_open = false;
      break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
      onMouseButton(event.button, true);
      break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
      onMouseButton(event.button, false);
      break;
    case SDL_EVENT_MOUSE_MOTION:
      onMouseMotion(event.motion);
      break;
    case SDL_EVENT_MOUSE_WHEEL:
      spin_rate = 0.F;
      if (hasModifier(SDL_GetModState(), SDL_KMOD_CTRL)) {
        camera.zoom(std::pow(WHEEL_DOLLY_FACTOR, event.wheel.y));
      } else {
        camera.dolly(std::pow(WHEEL_DOLLY_FACTOR, event.wheel.y));
      }
      break;
    case SDL_EVENT_KEY_DOWN:
      onKey(event.key);
      break;
    default:
      break;
  }
}

//-------------------------------------------------------------------------------------------------
void Viewer::Impl::onMouseButton(const SDL_MouseButtonEvent& event, bool down) {
  const auto mask = buttonMask(event.button);
  if (down) {
    spin_rate = 0.F;
    if (seek_mode and event.button == SDL_BUTTON_LEFT) {
      seek_mode = false;
      if (const auto point = pick(event.x, event.y); point) {
        camera.seek(*point, SEEK_APPROACH);
      }
      return;
    }
    buttons |= mask;
  } else {
    // Keep spinning if the trackball was released while in motion
    const auto recently_moved =
        (std::chrono::steady_clock::now() - last_motion_time) < SPIN_TIMEOUT;
    if (drag != DragMode::Rotate or not recently_moved) {
      spin_rate = 0.F;
    }
    buttons &= ~mask;
  }
  drag = dragMode(buttons, SDL_GetModState());
}

//-------------------------------------------------------------------------------------------------
void Viewer::Impl::onMouseMotion(const SDL_MouseMotionEvent& event) {
  drag = dragMode(buttons, SDL_GetModState());
  const auto now = std::chrono::steady_clock::now();
  const auto dt = std::chrono::duration<float>(now - last_motion_time).count();
  last_motion_time = now;

  switch (drag) {
    case DragMode::None:
      break;
    case DragMode::Rotate: {
      const auto [width, height] = windowSize();
      const auto [x0, y0] = toNormalised(event.x - event.xrel, event.y - event.yrel);
      const auto [x1, y1] = toNormalised(event.x, event.y);
      const auto delta = camera.trackball(x0, y0, x1, y1, width / height);
      // Track angular velocity for spinning after release
      const auto angle = 2.F * std::acos(std::clamp(delta.w, -1.F, 1.F));
      spin_axis = Vec3{ delta.x, delta.y, delta.z };
      spin_rate = (dt > 0.F and norm(spin_axis) > 0.F) ? angle / dt : 0.F;
    } break;
    case DragMode::Pan:
      camera.pan(event.xrel, event.yrel, windowSize().second);
      break;
    case DragMode::Dolly:
      camera.dolly(std::exp(event.yrel * DOLLY_GAIN));
      break;
  }
}

//-------------------------------------------------------------------------------------------------
void Viewer::Impl::onKey(const SDL_KeyboardEvent& event) {
  switch (event.key) {
    case SDLK_S:
      seek_mode = true;
      break;
    case SDLK_ESCAPE:
      seek_mode = false;
      break;
    case SDLK_V:
      viewAll();
      break;
    case SDLK_H:
      spin_rate = 0.F;
      if (hasModifier(event.mod, SDL_KMOD_SHIFT)) {
        home = camera;
      } else {
        camera = home;
      }
      break;
    case SDLK_F:
      if (not event.repeat) {
        toggleFps();
      }
      break;
    default:
      break;
  }
}

//-------------------------------------------------------------------------------------------------
void Viewer::Impl::toggleFps() {
  show_fps = not show_fps;
  fps_frame_count = 0;
  fps_sample_start = {};
  const auto title = show_fps ? std::format("{} | FPS: --", config.title) : config.title;
  if (not SDL_SetWindowTitle(window.get(), title.c_str())) {
    panic(std::format("SDL_SetWindowTitle: {}", SDL_GetError()));
  }
}

//-------------------------------------------------------------------------------------------------
void Viewer::Impl::reportFrame(std::chrono::steady_clock::time_point now) {
  if (fps_frame_count == 0U) {
    fps_sample_start = now;
  }
  ++fps_frame_count;
  const auto elapsed = now - fps_sample_start;
  if (elapsed < FPS_SAMPLE_INTERVAL) {
    return;
  }
  const auto seconds = std::chrono::duration<double>(elapsed).count();
  const auto fps = static_cast<double>(fps_frame_count) / seconds;
  if (not SDL_SetWindowTitle(window.get(),
                             std::format("{} | FPS: {:.1f}", config.title, fps).c_str())) {
    panic(std::format("SDL_SetWindowTitle: {}", SDL_GetError()));
  }
  fps_frame_count = 0;
}

//-------------------------------------------------------------------------------------------------
void Viewer::Impl::updateSpin(double dt) {
  if (not isSpinning()) {
    return;
  }
  camera.spin(grape::linalg::Quaternionf::fromAxisAngle(normalize(spin_axis),
                                                        spin_rate * static_cast<float>(dt)));
}

//-------------------------------------------------------------------------------------------------
auto Viewer::Impl::isSpinning() const -> bool {
  // Not spinning while the user is still dragging
  return spin_rate >= MIN_SPIN_RATE and drag == DragMode::None;
}

//-------------------------------------------------------------------------------------------------
auto Viewer::Impl::isIdle() const -> bool {
  // A pending sort result arrives as an event, so it need not be polled for
  return not dirty and not isSpinning();
}

//-------------------------------------------------------------------------------------------------
void Viewer::Impl::render() {
  const auto now = std::chrono::steady_clock::now();
  updateSpin(std::chrono::duration<double>(now - last_frame_time).count());
  last_frame_time = now;
  const auto rendered = renderer->render(camera, std::exchange(dirty, false) or isSpinning());
  if (show_fps and rendered) {
    reportFrame(now);
  }
}

//=================================================================================================
Viewer::Viewer(const Config& config) : impl_(std::make_unique<Impl>(config)) {
}

//-------------------------------------------------------------------------------------------------
Viewer::~Viewer() = default;

//-------------------------------------------------------------------------------------------------
void Viewer::setScene(std::vector<Splat> splats) {
  impl_->setScene(std::move(splats));
}

//-------------------------------------------------------------------------------------------------
auto Viewer::processEvents() -> bool {
  auto event = SDL_Event{};
  if (impl_->isIdle() and SDL_WaitEvent(&event)) {
    impl_->handleEvent(event);
  }
  while (SDL_PollEvent(&event)) {
    impl_->handleEvent(event);
  }
  return impl_->is_open;
}

//-------------------------------------------------------------------------------------------------
void Viewer::render() {
  impl_->render();
}

}  // namespace grape::splat
