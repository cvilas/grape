//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#include "window.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <functional>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include <SDL3/SDL_blendmode.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_pixels.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <SDL3/SDL_surface.h>
#include <SDL3/SDL_video.h>
#include <SDL3_ttf/SDL_ttf.h>

#include "drawing.h"
#include "grape/exception.h"
#include "grape/font/roboto_mono.h"

namespace grape::nav_display {

namespace {

constexpr auto HALF = 0.5F;

/// Two triangles that make a quad, of which vertices 0 and 3 are opposite corners
constexpr auto QUAD = std::array{ 0, 1, 2, 2, 1, 3 };

using SurfacePtr = std::unique_ptr<SDL_Surface, void (*)(SDL_Surface*)>;

/// Characters in the atlas: printable ASCII
constexpr auto FIRST_CHARACTER = ' ';
constexpr auto LAST_CHARACTER = '~';
constexpr auto NUM_CHARACTERS = LAST_CHARACTER - FIRST_CHARACTER + 1;

/// Between characters in the atlas (pixels), so that none shows at the edge of another
constexpr auto GAP = 1;

//-------------------------------------------------------------------------------------------------
constexpr auto toSdl(Color color) -> SDL_FColor {
  static constexpr auto MAX = 255.F;
  return {
    .r = static_cast<float>(color.red) / MAX,
    .g = static_cast<float>(color.green) / MAX,
    .b = static_cast<float>(color.blue) / MAX,
    .a = 1.F,
  };
}

//-------------------------------------------------------------------------------------------------
/// Panics with the SDL error if a call failed
void check(bool is_ok, const char* function) {
  if (!is_ok) {
    panic(std::format("{}: {}", function, SDL_GetError()));
  }
}

//-------------------------------------------------------------------------------------------------
/// @return The font, or nullptr on error
auto openFont() -> TTF_Font* {
  static constexpr auto INITIAL_SIZE = 16.F;
  const auto bytes = font::robotoMono();
  const auto properties = SDL_CreateProperties();
  SDL_SetPointerProperty(properties, TTF_PROP_FONT_CREATE_IOSTREAM_POINTER,
                         SDL_IOFromConstMem(bytes.data(), bytes.size()));
  SDL_SetBooleanProperty(properties, TTF_PROP_FONT_CREATE_IOSTREAM_AUTOCLOSE_BOOLEAN, true);
  SDL_SetFloatProperty(properties, TTF_PROP_FONT_CREATE_SIZE_FLOAT, INITIAL_SIZE);
  SDL_SetNumberProperty(properties, TTF_PROP_FONT_CREATE_FACE_NUMBER, font::ROBOTO_MONO_MEDIUM);
  auto* const font = TTF_OpenFontWithProperties(properties);
  SDL_DestroyProperties(properties);
  return font;
}

}  // namespace

//=================================================================================================
struct Window::Impl {
  /// Where the characters of a text size are in the atlas (pixels)
  struct Sheet {
    int top{ 0 };
    SDL_Point cell{};     //!< Size of a character
    float middle{ 0.F };  //!< From the top of a cell to half way up a capital letter

    /// @return Top left corner of a character, by its index
    [[nodiscard]] constexpr auto corner(int index) const -> SDL_Point {
      static constexpr auto NUM_COLUMNS = 16;
      return {
        .x = (index % NUM_COLUMNS) * (cell.x + GAP),
        .y = top + ((index / NUM_COLUMNS) * (cell.y + GAP)),
      };
    }
  };

  Impl(const char* title, double width, double height);
  [[nodiscard]] auto toPixels(Point point) const -> SDL_FPoint;
  void addTriangles(std::span<const Triangle> triangles);
  void addSegments(std::span<const Segment> segments);
  void addGlyphs(std::span<const Glyph> glyphs);
  void updateAtlas();
  void drawMesh(SDL_Texture* texture);

  // Members are destroyed in reverse order: SDL last
  std::unique_ptr<void, void (*)(void*)> sdl{ this, [](void* /*unused*/) {
                                               TTF_Quit();
                                               SDL_Quit();
                                             } };
  std::unique_ptr<SDL_Window, void (*)(SDL_Window*)> window{ nullptr, SDL_DestroyWindow };
  std::unique_ptr<SDL_Renderer, void (*)(SDL_Renderer*)> renderer{ nullptr, SDL_DestroyRenderer };
  std::unique_ptr<TTF_Font, void (*)(TTF_Font*)> font{ nullptr, TTF_CloseFont };

  SDL_FPoint drawing_size;
  SDL_FPoint centre{};  //!< Centre of the window (pixels)
  float scale{ 1.F };   //!< Pixels per unit of the drawing

  // All characters in all sizes, drawn once for each scale
  std::unique_ptr<SDL_Texture, void (*)(SDL_Texture*)> atlas{ nullptr, SDL_DestroyTexture };
  std::array<Sheet, TEXT_HEIGHTS.size()> sheets{};
  float atlas_scale{ 0.F };

  // Triangles to draw in a single call. Memory is kept from frame to frame.
  std::vector<SDL_Vertex> vertices;
  std::vector<int> indices;
};

//-------------------------------------------------------------------------------------------------
Window::Impl::Impl(const char* title, double width, double height)
  : drawing_size{ .x = static_cast<float>(width), .y = static_cast<float>(height) } {
  check(SDL_Init(SDL_INIT_VIDEO), "SDL_Init");
  check(TTF_Init(), "TTF_Init");
  window.reset(SDL_CreateWindow(title, static_cast<int>(width), static_cast<int>(height),
                                SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY));
  check(window != nullptr, "SDL_CreateWindow");
  // First choice because it uses the least CPU time. Also, SDL's default, OpenGL, runs on the CPU
  // on a Raspberry Pi desktop that has no monitor attached.
  renderer.reset(SDL_CreateRenderer(window.get(), "vulkan"));
  if (renderer == nullptr) {
    renderer.reset(SDL_CreateRenderer(window.get(), nullptr));
  }
  check(renderer != nullptr, "SDL_CreateRenderer");
  check(SDL_SetRenderVSync(renderer.get(), 1), "SDL_SetRenderVSync");
  check(SDL_SetRenderDrawBlendMode(renderer.get(), SDL_BLENDMODE_BLEND),
        "SDL_SetRenderDrawBlendMode");
  font.reset(openFont());
  check(font != nullptr, "TTF_OpenFontWithProperties");
}

//-------------------------------------------------------------------------------------------------
auto Window::Impl::toPixels(Point point) const -> SDL_FPoint {
  return {
    .x = centre.x + (scale * static_cast<float>(point.x)),
    .y = centre.y + (scale * static_cast<float>(point.y)),
  };
}

//-------------------------------------------------------------------------------------------------
void Window::Impl::addTriangles(std::span<const Triangle> triangles) {
  for (const auto& triangle : triangles) {
    for (const auto& corner : triangle.corners) {
      indices.push_back(static_cast<int>(vertices.size()));
      vertices.push_back(
          { .position = toPixels(corner), .color = toSdl(triangle.color), .tex_coord = {} });
    }
  }
}

//-------------------------------------------------------------------------------------------------
/// Converts segments to triangles. Each is a solid strip between two that fade out over a pixel,
/// which makes the edges smooth.
void Window::Impl::addSegments(std::span<const Segment> segments) {
  static constexpr auto FADE = 1.F;
  static constexpr auto OPACITY = std::array{ 0.F, 1.F, 1.F, 0.F };

  for (const auto& segment : segments) {
    const auto from = toPixels(segment.from);
    const auto to = toPixels(segment.to);
    const auto length = std::hypot(to.x - from.x, to.y - from.y);
    if (length <= 0.F) {
      continue;
    }
    const auto solid = std::max(static_cast<float>(segment.width) * scale, FADE) * HALF;
    // Corners of the strips across the segment: distance from its axis, and opacity
    const auto offsets = std::array{ -solid - FADE, -solid, solid, solid + FADE };
    const auto along = SDL_FPoint{ .x = (to.x - from.x) / length, .y = (to.y - from.y) / length };
    const auto base = static_cast<int>(vertices.size());
    for (auto i = 0UZ; i < offsets.size(); ++i) {
      const auto offset = offsets.at(i);
      auto color = toSdl(segment.color);
      color.a = OPACITY.at(i);
      // Ends extend by half the thickness, so that corners between segments have no notch
      const auto vertex = [&](SDL_FPoint end, float extend) -> SDL_Vertex {
        return { .position = { .x = end.x + (along.x * extend) - (along.y * offset),
                               .y = end.y + (along.y * extend) + (along.x * offset),
 },
                 .color = color,
                 .tex_coord = {},
 };
      };
      vertices.push_back(vertex(from, -solid));
      vertices.push_back(vertex(to, solid));
    }
    // Vertices alternate between the two ends, so each strip starts two after the one before
    for (const auto strip : { 0, 2, 4 }) {
      for (const auto corner : QUAD) {
        indices.push_back(base + strip + corner);
      }
    }
  }
}

//-------------------------------------------------------------------------------------------------
/// Draws all characters into a texture, unless it is there at the right scale
void Window::Impl::updateAtlas() {
  // Beyond these limits text is stretched: the texture must fit in 4096 pixels on a Raspberry Pi 4
  static constexpr auto MIN_SCALE = 0.25F;
  static constexpr auto MAX_SCALE = 4.F;
  const auto new_scale = std::clamp(scale, MIN_SCALE, MAX_SCALE);
  if (std::equal_to{}(new_scale, atlas_scale)) {
    return;
  }

  struct Image {
    SurfacePtr pixels;
    SDL_Rect target;
  };
  auto images = std::vector<Image>{};
  auto width = 0;
  auto height = 0;
  for (auto i = 0UZ; i < sheets.size(); ++i) {
    const auto size =
        TEXT_HEIGHTS.at(i) * static_cast<double>(new_scale) / font::ROBOTO_MONO_CAPITAL_HEIGHT;
    check(TTF_SetFontSize(font.get(), static_cast<float>(size)), "TTF_SetFontSize");
    auto cell = SDL_Point{};
    check(TTF_GetStringSize(font.get(), "H", 1UZ, &cell.x, &cell.y), "TTF_GetStringSize");
    auto capital_height = 0;
    check(TTF_GetGlyphMetrics(font.get(), 'H', nullptr, nullptr, nullptr, &capital_height, nullptr),
          "TTF_GetGlyphMetrics");
    sheets.at(i) = {
      .top = height,
      .cell = cell,
      .middle = static_cast<float>(TTF_GetFontAscent(font.get())) -
                (HALF * static_cast<float>(capital_height)),
    };
    for (auto k = 0; k < NUM_CHARACTERS; ++k) {
      static constexpr auto GLYPH_COLOR = SDL_Color{ .r = 255, .g = 255, .b = 255, .a = 255 };
      const auto corner = sheets.at(i).corner(k);
      const auto character = static_cast<char>(FIRST_CHARACTER + k);
      auto* const pixels = TTF_RenderText_Blended(font.get(), &character, 1UZ, GLYPH_COLOR);
      check(pixels != nullptr, "TTF_RenderText_Blended");
      images.push_back({
          .pixels = SurfacePtr{ pixels, SDL_DestroySurface },
          .target = { .x = corner.x, .y = corner.y, .w = cell.x, .h = cell.y },
      });
      width = std::max(width, corner.x + cell.x + GAP);
      height = std::max(height, corner.y + cell.y + GAP);
    }
  }

  const auto all =
      SurfacePtr{ SDL_CreateSurface(width, height, SDL_PIXELFORMAT_ARGB8888), SDL_DestroySurface };
  check(all != nullptr, "SDL_CreateSurface");
  for (const auto& image : images) {
    const auto source = SDL_Rect{ .x = 0, .y = 0, .w = image.target.w, .h = image.target.h };
    check(SDL_SetSurfaceBlendMode(image.pixels.get(), SDL_BLENDMODE_NONE),
          "SDL_SetSurfaceBlendMode");
    check(SDL_BlitSurface(image.pixels.get(), &source, all.get(), &image.target),
          "SDL_BlitSurface");
  }
  atlas.reset(SDL_CreateTextureFromSurface(renderer.get(), all.get()));
  check(atlas != nullptr, "SDL_CreateTextureFromSurface");
  atlas_scale = new_scale;
}

//-------------------------------------------------------------------------------------------------
/// Converts characters to rectangles that show their part of the atlas
void Window::Impl::addGlyphs(std::span<const Glyph> glyphs) {
  const auto stretch = scale / atlas_scale;
  const auto atlas_width = static_cast<float>(atlas->w);
  const auto atlas_height = static_cast<float>(atlas->h);
  for (const auto& glyph : glyphs) {
    const auto& sheet = sheets.at(std::to_underlying(glyph.size));
    const auto is_known =
        (glyph.character >= FIRST_CHARACTER) && (glyph.character <= LAST_CHARACTER);
    const auto corner = sheet.corner((is_known ? glyph.character : '?') - FIRST_CHARACTER);
    const auto atlas_left = static_cast<float>(corner.x);
    const auto atlas_top = static_cast<float>(corner.y);
    const auto cell_width = static_cast<float>(sheet.cell.x);
    const auto cell_height = static_cast<float>(sheet.cell.y);

    const auto middle = toPixels(glyph.centre);
    const auto cos = static_cast<float>(glyph.forward.x);
    const auto sin = static_cast<float>(glyph.forward.y);
    auto left = -HALF * cell_width * stretch;
    auto top = -sheet.middle * stretch;
    if (sin == 0.F) {  // aligned to whole pixels, level text is sharper
      left = std::round(middle.x + left) - middle.x;
      top = std::round(middle.y + top) - middle.y;
    }
    const auto base = static_cast<int>(vertices.size());
    for (const auto down : { 0.F, cell_height }) {
      for (const auto right : { 0.F, cell_width }) {
        const auto along = left + (right * stretch);
        const auto below = top + (down * stretch);
        vertices.push_back({
            .position = {
                .x = middle.x + (cos * along) - (sin * below),
                .y = middle.y + (sin * along) + (cos * below),
            },
            .color = toSdl(glyph.color),
            .tex_coord = {
                .x = (atlas_left + right) / atlas_width,
                .y = (atlas_top + down) / atlas_height,
            },
        });
      }
    }
    for (const auto vertex : QUAD) {
      indices.push_back(base + vertex);
    }
  }
}

//-------------------------------------------------------------------------------------------------
/// Draws the triangles added since the last call
void Window::Impl::drawMesh(SDL_Texture* texture) {
  SDL_RenderGeometry(renderer.get(), texture, vertices.data(), static_cast<int>(vertices.size()),
                     indices.data(), static_cast<int>(indices.size()));
  vertices.clear();
  indices.clear();
}

//-------------------------------------------------------------------------------------------------
Window::Window(const char* title, double width, double height)
  : impl_(std::make_unique<Impl>(title, width, height)) {
}

//-------------------------------------------------------------------------------------------------
Window::~Window() = default;

//-------------------------------------------------------------------------------------------------
auto Window::processEvents() -> bool {
  auto event = SDL_Event{};
  while (SDL_PollEvent(&event)) {
    if (event.type == SDL_EVENT_QUIT) {  // SDL sends this on SIGINT and SIGTERM too
      return false;
    }
    if (event.type == SDL_EVENT_KEY_DOWN) {
      if (event.key.key == SDLK_ESCAPE) {
        return false;
      }
      if (event.key.key == SDLK_F11) {
        const auto flags = SDL_GetWindowFlags(impl_->window.get());
        SDL_SetWindowFullscreen(impl_->window.get(), (flags & SDL_WINDOW_FULLSCREEN) == 0U);
      }
    }
  }
  return true;
}

//-------------------------------------------------------------------------------------------------
void Window::render(const Drawing& drawing) {
  auto* const renderer = impl_->renderer.get();
  auto width = 0;
  auto height = 0;
  check(SDL_GetCurrentRenderOutputSize(renderer, &width, &height),
        "SDL_GetCurrentRenderOutputSize");
  const auto size = SDL_FPoint{ .x = static_cast<float>(width), .y = static_cast<float>(height) };
  impl_->scale = std::min(size.x / impl_->drawing_size.x, size.y / impl_->drawing_size.y);
  impl_->centre = { .x = HALF * size.x, .y = HALF * size.y };
  impl_->updateAtlas();

  SDL_SetRenderDrawColor(renderer, 0, 0, 0, SDL_ALPHA_OPAQUE);
  SDL_RenderClear(renderer);
  impl_->addTriangles(drawing.triangles());
  impl_->addSegments(drawing.segments());
  impl_->drawMesh(nullptr);
  impl_->addGlyphs(drawing.glyphs());
  impl_->drawMesh(impl_->atlas.get());
  SDL_RenderPresent(renderer);
}

}  // namespace grape::nav_display
