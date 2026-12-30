//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/plot/window.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <limits>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <SDL3/SDL_blendmode.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_pixels.h>
#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_video.h>
#include <SDL3_ttf/SDL_ttf.h>

#include "axis.h"
#include "font.h"
#include "grape/exception.h"
#include "grape/plot/style.h"
#include "grape/plot/trace.h"

namespace {

using grape::plot::PointStyle;

// Layout. See README.md
constexpr auto BORDER_SZ = 20.F;        // Padding around the window
constexpr auto MARGIN_SZ = 5.F;         // Space between things
constexpr auto DEFAULT_FONT_PT = 15.F;  // Axis label and legend font size
constexpr auto TITLE_FONT_PT = 17.F;    // Title font size
constexpr auto TICK_FONT_PT = 13.F;     // Tick label font size
constexpr auto TICK_LEN = 6.F;          // Tick mark length
constexpr auto TICK_LABEL_LEN = 6;      // Max significant digits in tick labels
constexpr auto SWATCH_LEN = 16.F;       // Length of the line next to each name in the legend
constexpr auto LEGEND_POSITION = SDL_FPoint{ .x = 0.85F, .y = 0.08F };  // Initial. See legend_pos
constexpr auto HALF = 0.5F;

constexpr auto opaque(std::uint8_t red, std::uint8_t green, std::uint8_t blue) -> SDL_Color {
  return { .r = red, .g = green, .b = blue, .a = SDL_ALPHA_OPAQUE };
}

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)
constexpr auto BACKGROUND_COLOR = opaque(10, 10, 14);
constexpr auto TITLE_COLOR = opaque(240, 240, 240);
constexpr auto LABEL_COLOR = opaque(160, 160, 255);
constexpr auto GRID_COLOR = opaque(48, 48, 48);
constexpr auto AXIS_COLOR = opaque(200, 200, 200);
constexpr auto TICK_COLOR = opaque(180, 180, 180);
constexpr auto LEGEND_TEXT_COLOR = opaque(230, 230, 230);
constexpr auto LEGEND_BORDER_COLOR = opaque(160, 160, 160);
constexpr auto LEGEND_FILL_COLOR = SDL_Color{ .r = 18, .g = 18, .b = 18, .a = 216 };
constexpr auto FPS_COLOR = opaque(255, 255, 255);
// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

//-------------------------------------------------------------------------------------------------
/// Panic with the SDL error if a call returned false
void check(bool ok, const char* function) {
  if (not ok) {
    grape::panic(std::format("{}: {}", function, SDL_GetError()));
  }
}

/// @return ptr, or panics with the SDL error if it is nullptr
template <typename T>
auto check(T* ptr GRAPE_LIFETIMEBOUND, const char* function) -> T* {
  check(ptr != nullptr, function);
  return ptr;
}

}  // namespace

namespace grape::plot {

//-------------------------------------------------------------------------------------------------
// Not in an anonymous namespace, because Window::Impl has members of these types
// NOLINTBEGIN(misc-use-internal-linkage)
template <auto Function>
struct Deleter {
  template <typename T>
  void operator()(T* ptr) const {
    Function(ptr);
  }
};
using WindowPtr = std::unique_ptr<SDL_Window, Deleter<SDL_DestroyWindow>>;
using RendererPtr = std::unique_ptr<SDL_Renderer, Deleter<SDL_DestroyRenderer>>;
using TextEnginePtr = std::unique_ptr<TTF_TextEngine, Deleter<TTF_DestroyRendererTextEngine>>;
using FontPtr = std::unique_ptr<TTF_Font, Deleter<TTF_CloseFont>>;
using TextPtr = std::unique_ptr<TTF_Text, Deleter<TTF_DestroyText>>;

//-------------------------------------------------------------------------------------------------
/// Initialises SDL video and font subsystems for the lifetime of the object
struct Subsystems {
  Subsystems() {
    check(SDL_InitSubSystem(SDL_INIT_VIDEO), "SDL_InitSubSystem");
    if (not TTF_Init()) {
      SDL_QuitSubSystem(SDL_INIT_VIDEO);
      panic(std::format("TTF_Init: {}", SDL_GetError()));
    }
  }
  ~Subsystems() {
    TTF_Quit();
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
  }
  Subsystems(const Subsystems&) = delete;
  Subsystems(Subsystems&&) = delete;
  auto operator=(const Subsystems&) = delete;
  auto operator=(Subsystems&&) = delete;
};
// NOLINTEND(misc-use-internal-linkage)

}  // namespace grape::plot

namespace {

using grape::plot::FontPtr;
using grape::plot::RendererPtr;

//-------------------------------------------------------------------------------------------------
auto createRenderer(SDL_Window* window) -> RendererPtr {
  auto renderer = RendererPtr{ SDL_CreateRenderer(window, "gpu,opengl,opengles2") };
  if (renderer == nullptr) {
    renderer.reset(check(SDL_CreateRenderer(window, nullptr), "SDL_CreateRenderer"));
  }
  if (not SDL_SetRenderVSync(renderer.get(), SDL_RENDERER_VSYNC_ADAPTIVE)) {
    SDL_SetRenderVSync(renderer.get(), 1);
  }
  return renderer;
}

//-------------------------------------------------------------------------------------------------
auto openFont(float size_pt) -> FontPtr {
  const auto bytes = grape::plot::fontData();
  auto* stream = check(SDL_IOFromConstMem(bytes.data(), bytes.size()), "SDL_IOFromConstMem");
  static constexpr auto CLOSE_STREAM = true;
  return FontPtr{ check(TTF_OpenFontIO(stream, CLOSE_STREAM, size_pt), "TTF_OpenFontIO") };
}

//-------------------------------------------------------------------------------------------------
auto textSize(TTF_Text* text) -> SDL_FPoint {
  auto width = 0;
  auto height = 0;
  TTF_GetTextSize(text, &width, &height);
  return { .x = static_cast<float>(width), .y = static_cast<float>(height) };
}

//-------------------------------------------------------------------------------------------------
/// Draw text aligned to whole pixels, for sharpness
void drawText(TTF_Text* text, float left, float top) {
  TTF_DrawRendererText(text, std::round(left), std::round(top));
}

//-------------------------------------------------------------------------------------------------
void setText(TTF_Text* text, const std::string& string) {
  check(TTF_SetTextString(text, string.c_str(), string.size()), "TTF_SetTextString");
}

//-------------------------------------------------------------------------------------------------
/// A straight line from (x0, y0) to (x1, y1), in pixels relative to the centre of a symbol
struct Stroke {
  float x0, y0, x1, y1;
};

constexpr auto MAX_SYMBOL_PIXELS = 54UZ;  // 6 strokes of 9 pixels

/// @return The strokes that make up a symbol
constexpr auto strokes(PointStyle style) -> std::span<const Stroke> {
  // NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,modernize-use-designated-initializers)
  static constexpr auto DOT =
      std::to_array<Stroke>({ { -1, -1, 1, -1 }, { -1, 0, 1, 0 }, { -1, 1, 1, 1 } });
  static constexpr auto DIAMOND =
      std::to_array<Stroke>({ { 0, -4, 4, 0 }, { 4, 0, 0, 4 }, { 0, 4, -4, 0 }, { -4, 0, 0, -4 } });
  static constexpr auto TRIANGLE =
      std::to_array<Stroke>({ { 0, -4, 4, 4 }, { 4, 4, -4, 4 }, { -4, 4, 0, -4 } });
  static constexpr auto TRIANGLE_INVERTED =
      std::to_array<Stroke>({ { 0, 4, 4, -4 }, { 4, -4, -4, -4 }, { -4, -4, 0, 4 } });
  static constexpr auto STAR = std::to_array<Stroke>({
      { 0, -4, 3.5F, 2 },
      { 3.5F, 2, -3.5F, 2 },
      { -3.5F, 2, 0, -4 },
      { 0, 4, 3.5F, -2 },
      { 3.5F, -2, -3.5F, -2 },
      { -3.5F, -2, 0, 4 },
  });
  // Cross, square and plus, ordered such that combinations of them are contiguous
  static constexpr auto CROSS_SQUARE_PLUS = std::to_array<Stroke>({
      { -4, -4, 4, 4 },
      { 4, -4, -4, 4 },
      { -4, -4, 4, -4 },
      { 4, -4, 4, 4 },
      { 4, 4, -4, 4 },
      { -4, 4, -4, -4 },
      { -4, 0, 4, 0 },
      { 0, -4, 0, 4 },
  });
  static constexpr auto ALL = std::span{ CROSS_SQUARE_PLUS };
  switch (style) {
    case PointStyle::None:
      return {};
    case PointStyle::Dot:
      return DOT;
    case PointStyle::Cross:
      return ALL.first(2);
    case PointStyle::Plus:
      return ALL.last(2);
    case PointStyle::Square:
      return ALL.subspan(2, 4);
    case PointStyle::Diamond:
      return DIAMOND;
    case PointStyle::Star:
      return STAR;
    case PointStyle::Triangle:
      return TRIANGLE;
    case PointStyle::TriangleInverted:
      return TRIANGLE_INVERTED;
    case PointStyle::CrossSquare:
      return ALL.first(6);
    case PointStyle::PlusSquare:
      return ALL.last(6);
  }
  // NOLINTEND(cppcoreguidelines-avoid-magic-numbers,modernize-use-designated-initializers)
  return {};
}

}  // namespace

namespace grape::plot {

//=================================================================================================
struct Window::Impl {
  static constexpr auto MAX_TRACES = 64UZ;
  static constexpr auto MAX_POINTS_PER_TRACE = 65'536UZ;
  static constexpr auto MAX_ZOOM_HISTORY = 64UZ;

  /// What the user has chosen to see
  struct View {
    double x_width{ 0. };    // Width of most recent data to show. 0: show all
    std::optional<Range> y;  // Unset: fit to visible data
  };

  enum class Drag : std::uint8_t { None, Legend, Pan };

  Impl(int width, int height, const std::string& title);

  [[nodiscard]] auto createText(const FontPtr& font, SDL_Color color,
                                const std::string& string) const -> TextPtr;
  void handleEvent(const SDL_Event& event);
  void onMouseButtonDown(const SDL_MouseButtonEvent& event);
  void onMouseMotion(const SDL_MouseMotionEvent& event);
  void onMouseWheel(const SDL_MouseWheelEvent& event);

  void render();
  void updateLayout();
  void updateAxes(std::size_t num_traces);
  void setColor(SDL_Color color) const;
  void drawAxes() const;
  void drawTickLabel(double value, SDL_FPoint anchor, SDL_FPoint align) const;
  void drawLabels() const;
  void drawTrace(const Trace& trace, std::span<const Sample> samples);
  void drawLegend();
  void drawFps();

  // Members are destroyed in reverse order: text before fonts and engine, SDL last
  Subsystems subsystems;
  WindowPtr window;
  RendererPtr renderer;
  TextEnginePtr text_engine;
  FontPtr default_font{ openFont(DEFAULT_FONT_PT) };
  FontPtr tick_font{ openFont(TICK_FONT_PT) };
  FontPtr title_font{ openFont(TITLE_FONT_PT) };
  TextPtr title_text;
  TextPtr x_label;
  TextPtr y_label;
  TextPtr tick_label;  // Reused for all ticks
  std::vector<TextPtr> legend_names;

  // Traces are only ever added. Those below trace_count can be accessed without locking.
  std::array<std::unique_ptr<Trace>, MAX_TRACES> traces;
  std::atomic<std::size_t> trace_count{ 0 };
  std::mutex create_mutex;

  std::atomic<bool> is_open{ true };
  View view;
  std::vector<View> zoom_history;
  Drag drag{ Drag::None };

  SDL_FPoint window_size{};
  SDL_FRect plot_area{};
  Axis x_axis;
  Axis y_axis;

  bool legend_enabled{ true };
  SDL_FPoint legend_pos{ LEGEND_POSITION };  // Top left, as a fraction of window size
  SDL_FRect legend_area{};

  bool show_fps{ false };
  std::uint64_t fps_start_ms{ 0 };
  int fps_frames{ 0 };
  double fps{ 0. };

  // Working memory, reused across frames. See updateLayout
  std::array<std::vector<Sample>, MAX_TRACES> visible;  // Decimated samples of each trace
  std::vector<SDL_FPoint> points;
  std::vector<SDL_FPoint> shape;
  std::vector<SDL_FRect> stems;
};

//-------------------------------------------------------------------------------------------------
Window::Impl::Impl(int width, int height, const std::string& title)
  : window(check(SDL_CreateWindow(title.c_str(), width, height, SDL_WINDOW_RESIZABLE),
                 "SDL_CreateWindow"))
  , renderer(createRenderer(window.get()))
  , text_engine(
        check(TTF_CreateRendererTextEngine(renderer.get()), "TTF_CreateRendererTextEngine")) {
  TTF_SetFontStyle(title_font.get(), TTF_STYLE_BOLD);
  title_text = createText(title_font, TITLE_COLOR, title);
  x_label = createText(default_font, LABEL_COLOR, "");
  y_label = createText(default_font, LABEL_COLOR, "");
  tick_label = createText(tick_font, TICK_COLOR, "");
  legend_names.reserve(MAX_TRACES);
  zoom_history.reserve(MAX_ZOOM_HISTORY);
  updateLayout();
}

//-------------------------------------------------------------------------------------------------
auto Window::Impl::createText(const FontPtr& font, SDL_Color color, const std::string& string) const
    -> TextPtr {
  auto text =
      TextPtr{ check(TTF_CreateText(text_engine.get(), font.get(), string.c_str(), string.size()),
                     "TTF_CreateText") };
  check(TTF_SetTextColor(text.get(), color.r, color.g, color.b, color.a), "TTF_SetTextColor");
  return text;
}

//-------------------------------------------------------------------------------------------------
void Window::Impl::updateLayout() {
  static constexpr auto LEFT = BORDER_SZ + (TICK_LABEL_LEN * TICK_FONT_PT) + MARGIN_SZ + TICK_LEN;
  static constexpr auto TOP = BORDER_SZ + TITLE_FONT_PT + MARGIN_SZ;
  static constexpr auto BOTTOM =
      BORDER_SZ + DEFAULT_FONT_PT + MARGIN_SZ + TICK_FONT_PT + MARGIN_SZ + TICK_LEN;
  auto width = 0;
  auto height = 0;
  check(SDL_GetWindowSize(window.get(), &width, &height), "SDL_GetWindowSize");
  window_size = { .x = static_cast<float>(width), .y = static_cast<float>(height) };
  plot_area = {
    .x = LEFT,
    .y = TOP,
    .w = std::max(window_size.x - LEFT - BORDER_SZ, 1.F),
    .h = std::max(window_size.y - TOP - BOTTOM, 1.F),
  };

  // Reserve for the most samples that fit, so that memory is allocated only if the window grows
  const auto max_columns = static_cast<std::size_t>(std::ceil(plot_area.w)) + 2;
  const auto max_samples = 2 * (max_columns + 1);  // See decimate()
  for (auto& samples : visible) {
    samples.reserve(max_samples);
  }
  points.reserve(max_samples);
  stems.reserve(max_samples);
  shape.reserve(max_samples * MAX_SYMBOL_PIXELS);
}

//-------------------------------------------------------------------------------------------------
/// Set the range of both axes, and collect the samples to draw
void Window::Impl::updateAxes(std::size_t num_traces) {
  static constexpr auto EMPTY = Range{
    .min = std::numeric_limits<double>::max(),
    .max = std::numeric_limits<double>::lowest(),
  };
  const auto non_empty = [](const Range& range) {
    return widened((range.min <= range.max) ? range : Range{});
  };

  auto histories = std::array<std::span<const Sample>, MAX_TRACES>{};
  auto x_range = EMPTY;
  for (auto i = 0UZ; i < num_traces; ++i) {
    const auto history = histories.at(i) = traces.at(i)->history();
    if (not history.empty()) {
      x_range.min = std::min(x_range.min, history.front().x);
      x_range.max = std::max(x_range.max, history.back().x);
    }
  }
  if (view.x_width > 0.) {
    x_range.min = x_range.max - view.x_width;
  }
  x_range = non_empty(x_range);
  x_axis = {
    .range = x_range,
    .origin = static_cast<double>(plot_area.x),
    .scale = static_cast<double>(plot_area.w) / x_range.width(),
  };

  auto y_range = EMPTY;
  for (auto i = 0UZ; i < num_traces; ++i) {
    visible.at(i) = decimate(histories.at(i), x_axis, std::move(visible.at(i)));
    for (const auto& sample : visible.at(i)) {
      if (x_range.contains(sample.x)) {
        y_range.min = std::min(y_range.min, sample.y);
        y_range.max = std::max(y_range.max, sample.y);
      }
    }
  }
  y_range = non_empty(y_range);
  static constexpr auto Y_PAD = 0.05;
  const auto pad = y_range.width() * Y_PAD;
  y_range = widened(view.y.value_or(Range{ .min = y_range.min - pad, .max = y_range.max + pad }));
  y_axis = {
    .range = y_range,
    .origin = static_cast<double>(plot_area.y + plot_area.h),
    .scale = -static_cast<double>(plot_area.h) / y_range.width(),
  };
}

//-------------------------------------------------------------------------------------------------
void Window::Impl::setColor(SDL_Color color) const {
  SDL_SetRenderDrawColor(renderer.get(), color.r, color.g, color.b, color.a);
}

//-------------------------------------------------------------------------------------------------
/// Draw the axes, and a grid line, tick mark and label at regular intervals along each
void Window::Impl::drawAxes() const {
  const auto for_each_tick = [](const Range& range, int num_steps, const auto& draw) {
    static constexpr auto TOLERANCE = 1e-6;  // of a step, for ticks at the ends of the range
    const auto step = niceStep(range.width(), num_steps);
    const auto first = std::ceil((range.min / step) - TOLERANCE);
    const auto last = std::floor((range.max / step) + TOLERANCE);
    for (auto i = 0; i <= static_cast<int>(last - first); ++i) {
      draw(((first + i) * step) + 0.);  // +0 turns -0 into 0
    }
  };
  static constexpr auto NUM_X_STEPS = 6;
  static constexpr auto NUM_Y_STEPS = 5;
  auto* const rdr = renderer.get();
  const auto left = plot_area.x;
  const auto top = plot_area.y;
  const auto right = plot_area.x + plot_area.w;
  const auto bottom = plot_area.y + plot_area.h;

  for_each_tick(x_axis.range, NUM_X_STEPS, [&](double value) {
    const auto px = x_axis.toPixel(value);
    setColor(GRID_COLOR);
    SDL_RenderLine(rdr, px, top, px, bottom);
    setColor(TICK_COLOR);
    SDL_RenderLine(rdr, px, bottom, px, bottom + TICK_LEN);
    drawTickLabel(value, { .x = px, .y = bottom + TICK_LEN + MARGIN_SZ }, { .x = HALF, .y = 0.F });
  });
  for_each_tick(y_axis.range, NUM_Y_STEPS, [&](double value) {
    const auto py = y_axis.toPixel(value);
    setColor(GRID_COLOR);
    SDL_RenderLine(rdr, left, py, right, py);
    setColor(TICK_COLOR);
    SDL_RenderLine(rdr, left - TICK_LEN, py, left, py);
    drawTickLabel(value, { .x = left - TICK_LEN - MARGIN_SZ, .y = py }, { .x = 1.F, .y = HALF });
  });

  setColor(AXIS_COLOR);
  const auto lines = std::to_array<SDL_FPoint>(
      { { .x = left, .y = top }, { .x = left, .y = bottom }, { .x = right, .y = bottom } });
  SDL_RenderLines(rdr, lines.data(), static_cast<int>(lines.size()));
}

//-------------------------------------------------------------------------------------------------
/// @param anchor Position of the label
/// @param align Point on the label to place at the anchor, as a fraction of label size
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void Window::Impl::drawTickLabel(double value, SDL_FPoint anchor, SDL_FPoint align) const {
  setText(tick_label.get(), std::format("{:.{}g}", value, TICK_LABEL_LEN));
  const auto size = textSize(tick_label.get());
  drawText(tick_label.get(), anchor.x - (align.x * size.x), anchor.y - (align.y * size.y));
}

//-------------------------------------------------------------------------------------------------
void Window::Impl::drawLabels() const {
  const auto title_size = textSize(title_text.get());
  const auto x_size = textSize(x_label.get());
  const auto y_size = textSize(y_label.get());
  drawText(title_text.get(), plot_area.x + (HALF * (plot_area.w - title_size.x)), BORDER_SZ);
  drawText(x_label.get(), plot_area.x + plot_area.w - x_size.x,
           window_size.y - BORDER_SZ - x_size.y);
  drawText(y_label.get(), plot_area.x - y_size.x - MARGIN_SZ, plot_area.y - y_size.y);
}

//-------------------------------------------------------------------------------------------------
void Window::Impl::drawTrace(const Trace& trace, std::span<const Sample> samples) {
  if (samples.empty()) {
    return;
  }
  auto* const rdr = renderer.get();
  const auto color = trace.color();
  setColor({ .r = color.r, .g = color.g, .b = color.b, .a = color.a });

  points.clear();
  for (const auto& sample : samples) {
    points.push_back({ .x = x_axis.toPixel(sample.x), .y = y_axis.toPixel(sample.y) });
  }

  switch (trace.lineStyle()) {
    case LineStyle::None:
      break;
    case LineStyle::Line:
      SDL_RenderLines(rdr, points.data(), static_cast<int>(points.size()));
      break;
    case LineStyle::Step:
      shape.clear();
      for (const auto& point : points) {
        if (not shape.empty()) {
          shape.push_back({ .x = point.x, .y = shape.back().y });
        }
        shape.push_back(point);
      }
      SDL_RenderLines(rdr, shape.data(), static_cast<int>(shape.size()));
      break;
    case LineStyle::Lollipop: {
      const auto base = std::clamp(y_axis.toPixel(0.), plot_area.y, plot_area.y + plot_area.h);
      stems.clear();
      for (const auto& point : points) {
        stems.push_back({
            .x = point.x,
            .y = std::min(point.y, base),
            .w = 1.F,
            .h = std::abs(point.y - base),
        });
      }
      SDL_RenderFillRects(rdr, stems.data(), static_cast<int>(stems.size()));
      break;
    }
  }

  // Draw symbols pixel by pixel, so that a single call draws all of them
  shape.clear();
  for (const auto& stroke : strokes(trace.pointStyle())) {
    const auto dx = stroke.x1 - stroke.x0;
    const auto dy = stroke.y1 - stroke.y0;
    const auto num_steps = static_cast<int>(std::ceil(std::max(std::abs(dx), std::abs(dy))));
    for (auto i = 0; i <= num_steps; ++i) {
      const auto frac = static_cast<float>(i) / static_cast<float>(num_steps);
      const auto px = std::round(stroke.x0 + (dx * frac));
      const auto py = std::round(stroke.y0 + (dy * frac));
      for (const auto& point : points) {
        shape.push_back({ .x = point.x + px, .y = point.y + py });
      }
    }
  }
  if (not shape.empty()) {
    SDL_RenderPoints(rdr, shape.data(), static_cast<int>(shape.size()));
  }
}

//-------------------------------------------------------------------------------------------------
void Window::Impl::drawLegend() {
  if (not legend_enabled or legend_names.empty()) {
    return;
  }
  const auto row_height = static_cast<float>(TTF_GetFontHeight(default_font.get()));
  auto name_width = 0.F;
  for (const auto& name : legend_names) {
    name_width = std::max(name_width, textSize(name.get()).x);
  }
  legend_area = {
    .x = std::round(legend_pos.x * window_size.x),
    .y = std::round(legend_pos.y * window_size.y),
    .w = MARGIN_SZ + SWATCH_LEN + MARGIN_SZ + name_width + MARGIN_SZ,
    .h = MARGIN_SZ + (row_height * static_cast<float>(legend_names.size())) + MARGIN_SZ,
  };

  auto* const rdr = renderer.get();
  SDL_SetRenderDrawBlendMode(rdr, SDL_BLENDMODE_BLEND);
  setColor(LEGEND_FILL_COLOR);
  SDL_RenderFillRect(rdr, &legend_area);
  SDL_SetRenderDrawBlendMode(rdr, SDL_BLENDMODE_NONE);
  setColor(LEGEND_BORDER_COLOR);
  SDL_RenderRect(rdr, &legend_area);

  const auto left = legend_area.x + MARGIN_SZ;
  auto top = legend_area.y + MARGIN_SZ;
  for (auto i = 0UZ; i < legend_names.size(); ++i) {
    const auto color = traces.at(i)->color();
    const auto middle = top + (HALF * row_height);
    setColor({ .r = color.r, .g = color.g, .b = color.b, .a = color.a });
    SDL_RenderLine(rdr, left, middle, left + SWATCH_LEN, middle);
    drawText(legend_names.at(i).get(), left + SWATCH_LEN + MARGIN_SZ, top);
    top += row_height;
  }
}

//-------------------------------------------------------------------------------------------------
void Window::Impl::drawFps() {
  static constexpr auto UPDATE_INTERVAL_MS = 500U;
  static constexpr auto MS_PER_SEC = 1000.;
  ++fps_frames;
  const auto now = SDL_GetTicks();
  const auto elapsed = now - fps_start_ms;
  if (elapsed >= UPDATE_INTERVAL_MS) {
    fps = fps_frames * MS_PER_SEC / static_cast<double>(elapsed);
    fps_frames = 0;
    fps_start_ms = now;
  }
  setColor(FPS_COLOR);
  SDL_RenderDebugText(renderer.get(), MARGIN_SZ, MARGIN_SZ,
                      std::format("FPS: {:.1f}", fps).c_str());
}

//-------------------------------------------------------------------------------------------------
void Window::Impl::render() {
  const auto num_traces = trace_count.load(std::memory_order_acquire);
  while (legend_names.size() < num_traces) {
    legend_names.push_back(
        createText(default_font, LEGEND_TEXT_COLOR, traces.at(legend_names.size())->name()));
  }
  updateLayout();
  updateAxes(num_traces);

  auto* const rdr = renderer.get();
  setColor(BACKGROUND_COLOR);
  SDL_RenderClear(rdr);
  drawLabels();
  drawAxes();
  const auto clip = SDL_Rect{
    .x = static_cast<int>(plot_area.x),
    .y = static_cast<int>(plot_area.y),
    .w = static_cast<int>(plot_area.w),
    .h = static_cast<int>(plot_area.h),
  };
  SDL_SetRenderClipRect(rdr, &clip);
  for (auto i = 0UZ; i < num_traces; ++i) {
    drawTrace(*traces.at(i), visible.at(i));
  }
  SDL_SetRenderClipRect(rdr, nullptr);
  drawLegend();
  if (show_fps) {
    drawFps();
  }
  SDL_RenderPresent(rdr);
}

//-------------------------------------------------------------------------------------------------
void Window::Impl::handleEvent(const SDL_Event& event) {
  if (event.type == SDL_EVENT_QUIT) {
    is_open = false;
    return;
  }
  if (SDL_GetWindowFromEvent(&event) != window.get()) {
    return;
  }
  switch (event.type) {
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
      is_open = false;
      break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
      onMouseButtonDown(event.button);
      break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
      if (event.button.button == SDL_BUTTON_LEFT) {
        drag = Drag::None;
      }
      break;
    case SDL_EVENT_MOUSE_MOTION:
      onMouseMotion(event.motion);
      break;
    case SDL_EVENT_MOUSE_WHEEL:
      onMouseWheel(event.wheel);
      break;
    case SDL_EVENT_KEY_DOWN:
      if (event.key.key == SDLK_F) {
        show_fps = not show_fps;
      }
      break;
    default:
      break;
  }
}

//-------------------------------------------------------------------------------------------------
void Window::Impl::onMouseButtonDown(const SDL_MouseButtonEvent& event) {
  if (event.button != SDL_BUTTON_LEFT) {
    return;
  }
  const auto pointer = SDL_FPoint{ .x = event.x, .y = event.y };
  if (legend_enabled and SDL_PointInRectFloat(&pointer, &legend_area)) {
    drag = Drag::Legend;
  } else if (SDL_PointInRectFloat(&pointer, &plot_area)) {
    if (event.clicks == 2) {
      view = {};
      zoom_history.clear();
    } else {
      drag = Drag::Pan;
    }
  }
}

//-------------------------------------------------------------------------------------------------
void Window::Impl::onMouseMotion(const SDL_MouseMotionEvent& event) {
  if (drag == Drag::Legend) {
    legend_pos.x += event.xrel / window_size.x;
    legend_pos.y += event.yrel / window_size.y;
  } else if (drag == Drag::Pan and event.yrel != 0.F) {
    // Several events may arrive between frames. Each builds on the range set by the previous.
    const auto range = view.y.value_or(y_axis.range);
    const auto shift = -static_cast<double>(event.yrel) / y_axis.scale;
    view.y = { .min = range.min + shift, .max = range.max + shift };
  }
}

//-------------------------------------------------------------------------------------------------
void Window::Impl::onMouseWheel(const SDL_MouseWheelEvent& event) {
  static constexpr auto ZOOM_IN = 0.8;
  const auto pointer = SDL_FPoint{ .x = event.mouse_x, .y = event.mouse_y };
  if (event.y == 0.F or not SDL_PointInRectFloat(&pointer, &plot_area)) {
    return;
  }
  const auto zoom_in = event.y > 0.F;
  if ((SDL_GetModState() & SDL_KMOD_CTRL) != 0) {
    // Scale the y range about the pointer
    const auto range = view.y.value_or(y_axis.range);
    const auto pivot = y_axis.toValue(event.mouse_y);
    const auto factor = zoom_in ? ZOOM_IN : 1. / ZOOM_IN;
    view.y = {
      .min = pivot + ((range.min - pivot) * factor),
      .max = pivot + ((range.max - pivot) * factor),
    };
  } else if (zoom_in) {
    if (zoom_history.size() < MAX_ZOOM_HISTORY) {
      zoom_history.push_back(view);
    }
    view.x_width = ZOOM_IN * ((view.x_width > 0.) ? view.x_width : x_axis.range.width());
  } else if (not zoom_history.empty()) {
    view = zoom_history.back();
    zoom_history.pop_back();
  }
}

//=================================================================================================
Window::Window(int width, int height, const std::string& title)
  : impl_(std::make_unique<Impl>(width, height, title)) {
}

//-------------------------------------------------------------------------------------------------
Window::~Window() = default;

//-------------------------------------------------------------------------------------------------
void Window::setTitleText(const std::string& title) {
  setText(impl_->title_text.get(), title);
  check(SDL_SetWindowTitle(impl_->window.get(), title.c_str()), "SDL_SetWindowTitle");
}

//-------------------------------------------------------------------------------------------------
void Window::setAxisText(AxisId id, const std::string& label) {
  setText((id == AxisId::AxisX ? impl_->x_label : impl_->y_label).get(), label);
}

//-------------------------------------------------------------------------------------------------
void Window::enableLegend(bool on) {
  impl_->legend_enabled = on;
}

//-------------------------------------------------------------------------------------------------
auto Window::isLegendEnabled() const -> bool {
  return impl_->legend_enabled;
}

//-------------------------------------------------------------------------------------------------
auto Window::isOpen() const -> bool {
  return impl_->is_open;
}

//-------------------------------------------------------------------------------------------------
auto Window::createTrace(const std::string& name) -> Trace& {
  const auto lock = std::scoped_lock(impl_->create_mutex);
  if (auto* const existing = trace(name); existing != nullptr) {
    return *existing;
  }
  const auto index = impl_->trace_count.load(std::memory_order_relaxed);
  if (index == Impl::MAX_TRACES) {
    panic("Too many traces");
  }
  auto& slot = impl_->traces.at(index);
  // NOLINTNEXTLINE(cppcoreguidelines-owning-memory) - the constructor is private
  slot.reset(new Trace(name, traceColor(index), Impl::MAX_POINTS_PER_TRACE));
  impl_->trace_count.store(index + 1, std::memory_order_release);
  return *slot;
}

//-------------------------------------------------------------------------------------------------
auto Window::trace(const std::string& name) const -> Trace* {
  const auto count = impl_->trace_count.load(std::memory_order_acquire);
  for (auto i = 0UZ; i < count; ++i) {
    if (impl_->traces.at(i)->name() == name) {
      return impl_->traces.at(i).get();
    }
  }
  return nullptr;
}

//-------------------------------------------------------------------------------------------------
auto Window::processEvents() -> bool {
  auto event = SDL_Event{};
  while (SDL_PollEvent(&event)) {
    impl_->handleEvent(event);
  }
  return impl_->is_open;
}

//-------------------------------------------------------------------------------------------------
void Window::render() {
  impl_->render();
}

}  // namespace grape::plot
