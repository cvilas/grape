//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#include "symbology.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <initializer_list>
#include <limits>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "drawing.h"
#include "grape/nav_interface/so3.h"
#include "grape/nav_interface/types.h"

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,modernize-use-designated-initializers)

namespace grape::nav_display {

namespace {

constexpr auto DEG = std::numbers::pi / 180.;

// Colours have the meaning they have on aircraft. White stands out from all of the others.
constexpr auto WHITE = Drawing::WHITE;
constexpr auto BLACK = Color{};
constexpr auto SKY = Color{ .red = 25U, .green = 100U, .blue = 200U };
constexpr auto GROUND = Color{ .red = 115U, .green = 70U, .blue = 25U };
constexpr auto PANEL = Color{ .red = 45U, .green = 45U, .blue = 50U };

// Layout
constexpr auto BALL_RADIUS = 255.;  //!< Attitude: sky, ground and pitch ladder
constexpr auto TAPE_X = 310.;       //!< Edge of the tapes that faces the centre
constexpr auto TAPE_WIDTH = 144.;
constexpr auto TAPE_HALF_HEIGHT = 200.;
constexpr auto VERTICAL_SPEED_X = 464.;
constexpr auto VERTICAL_SPEED_WIDTH = 42.;
constexpr auto HEADING_Y = 318.;
constexpr auto HEADING_HEIGHT = 38.;
constexpr auto HEADING_HALF_WIDTH = 240.;

/// The values that are read most often are larger than the scales
constexpr auto READOUT_SIZE = TextSize::Medium;
constexpr auto SCALE_TEXT_HEIGHT = textHeight(TextSize::Small);

enum class Side : std::uint8_t { Left, Right };

//-------------------------------------------------------------------------------------------------
void fillBox(Drawing& out, Point min, Point max, Color color) {
  out.fill({ { min, { max.x, min.y }, max, { min.x, max.y } } }, color);
}

//-------------------------------------------------------------------------------------------------
/// @return Points on the edge of the attitude ball, between two angles clockwise from the right
/// (rad)
auto ballArc(double from, double to) -> std::array<Point, 65U> {
  auto arc = std::array<Point, 65U>{};
  for (auto i = 0UZ; i < arc.size(); ++i) {
    const auto angle = std::lerp(from, to, static_cast<double>(i) / (arc.size() - 1.));
    arc.at(i) = { .x = BALL_RADIUS * std::cos(angle), .y = BALL_RADIUS * std::sin(angle) };
  }
  return arc;
}

//-------------------------------------------------------------------------------------------------
/// Draws what does not depend on the state: the layout is the same with and without it
void drawPanels(Drawing& out) {
  out.path(ballArc(0., 2. * std::numbers::pi));
  fillBox(out, { -TAPE_X - TAPE_WIDTH, -TAPE_HALF_HEIGHT }, { -TAPE_X, TAPE_HALF_HEIGHT }, PANEL);
  fillBox(out, { TAPE_X, -TAPE_HALF_HEIGHT }, { TAPE_X + TAPE_WIDTH, TAPE_HALF_HEIGHT }, PANEL);
  fillBox(out, { VERTICAL_SPEED_X, -TAPE_HALF_HEIGHT },
          { VERTICAL_SPEED_X + VERTICAL_SPEED_WIDTH, TAPE_HALF_HEIGHT }, PANEL);
  fillBox(out, { -HEADING_HALF_WIDTH, HEADING_Y },
          { HEADING_HALF_WIDTH, HEADING_Y + HEADING_HEIGHT }, PANEL);

  static constexpr auto TITLE_X = TAPE_X + (TAPE_WIDTH / 2.);
  static constexpr auto TITLE_Y = -TAPE_HALF_HEIGHT - 20.;
  out.text({ -TITLE_X, TITLE_Y }, "GS M/S", Align::Centre);
  out.text({ TITLE_X, TITLE_Y }, "ALT M", Align::Centre);
  out.text({ VERTICAL_SPEED_X + (VERTICAL_SPEED_WIDTH / 2.), TITLE_Y }, "VS", Align::Centre);
}

//-------------------------------------------------------------------------------------------------
/// Covers every instrument with a red flag. Each has words on it: not everyone can tell red.
void drawFlags(Drawing& out) {
  const auto flag = [&out](Point centre, std::string_view label, TextSize size) {
    const auto height = textHeight(size);
    const auto half_width = (0.5 * height * static_cast<double>(label.size())) + (0.4 * height);
    fillBox(out, { centre.x - half_width, centre.y - height },
            { centre.x + half_width, centre.y + height }, WARNING_COLOR);
    out.text(centre, label, Align::Centre, size);
  };
  out.fill(ballArc(0., 2. * std::numbers::pi), PANEL);
  static constexpr auto TAPE_CENTRE = TAPE_X + (TAPE_WIDTH / 2.);
  flag({ 0., 0. }, "NO DATA", TextSize::Large);
  flag({ -TAPE_CENTRE, 0. }, "GS", READOUT_SIZE);
  flag({ TAPE_CENTRE, 0. }, "ALT", READOUT_SIZE);
  flag({ VERTICAL_SPEED_X + (VERTICAL_SPEED_WIDTH / 2.), 0. }, "VS", TextSize::Small);
  flag({ 0., HEADING_Y + (HEADING_HEIGHT / 2.) }, "HDG", TextSize::Small);
}

//-------------------------------------------------------------------------------------------------
/// Black with a white edge, to stand out from both sky and ground
void drawAircraft(Drawing& out) {
  for (const auto& [color, width] : { std::pair{ WHITE, 10. }, std::pair{ BLACK, 6. } }) {
    out.setPen(color, width);
    out.path({ { { -125., 0. }, { -55., 0. }, { -55., 16. } } });
    out.path({ { { 125., 0. }, { 55., 0. }, { 55., 16. } } });
    out.path({ { { -2., 0. }, { 2., 0. } } });
  }
  out.setPen(WHITE);
}

//-------------------------------------------------------------------------------------------------
/// Sky, ground and the horizon between them. Some of each is visible at any attitude, to show the
/// way back to level.
/// @param horizon Distance of the horizon below the centre
void drawSkyAndGround(Drawing& out, double horizon) {
  static constexpr auto MIN_VISIBLE = 20.;
  static constexpr auto LIMIT = BALL_RADIUS - MIN_VISIBLE;
  const auto angle = std::asin(std::clamp(horizon, -LIMIT, LIMIT) / BALL_RADIUS);
  const auto ground = ballArc(angle, std::numbers::pi - angle);
  out.fill(ballArc(0., 2. * std::numbers::pi), SKY);
  out.fill(ground, GROUND);
  out.path({ { ground.back(), ground.front() } });
}

//-------------------------------------------------------------------------------------------------
/// Lines at fixed angles above (solid) and below (dashed) the horizon, with ticks that point to it
void drawPitchLadder(Drawing& out, double pitch, double pixels_per_degree) {
  static constexpr auto STEP = 10;
  static constexpr auto MAX_OFFSET = 180.;  // keeps the labels inside the ball
  static constexpr auto INNER = 40.;
  static constexpr auto OUTER = 100.;
  static constexpr auto TICK = 10.;
  static constexpr auto NUM_DASHES = 3;
  static constexpr auto DASH_PITCH = (OUTER - INNER) / (NUM_DASHES - 0.5);

  for (auto rung = -90; rung <= 90; rung += STEP) {
    const auto offset = ((pitch / DEG) - rung) * pixels_per_degree;
    if ((rung == 0) || (std::abs(offset) > MAX_OFFSET)) {
      continue;
    }
    for (const auto side : { -1., 1. }) {
      if (rung > 0) {
        out.path({ {
            { side * INNER, offset },
            { side * OUTER, offset },
            { side * OUTER, offset + TICK },
        } });
      } else {
        out.path({ { { side * OUTER, offset }, { side * OUTER, offset - TICK } } });
        for (auto dash = 0; dash < NUM_DASHES; ++dash) {
          const auto start = INNER + (dash * DASH_PITCH);
          out.path(
              { { { side * start, offset }, { side * (start + (DASH_PITCH / 2.)), offset } } });
        }
      }
      out.text({ side * (OUTER + 22.), offset }, std::to_string(std::abs(rung)), Align::Centre);
    }
  }
}

//-------------------------------------------------------------------------------------------------
void drawAttitude(Drawing& out, const nav_interface::EulerAngles& attitude) {
  static constexpr auto PIXELS_PER_DEGREE = 10.;
  out.setRotation(-attitude.roll);
  drawSkyAndGround(out, attitude.pitch / DEG * PIXELS_PER_DEGREE);
  drawPitchLadder(out, attitude.pitch, PIXELS_PER_DEGREE);
  out.setRotation(0.);
  drawAircraft(out);
}

//-------------------------------------------------------------------------------------------------
/// A fixed scale, and a pointer that stays on the side of the sky
void drawBank(Drawing& out, double roll) {
  static constexpr auto RADIUS = BALL_RADIUS + 25.;
  for (const auto mark : { -60., -45., -30., -20., -10., 0., 10., 20., 30., 45., 60. }) {
    const auto is_major = std::fmod(mark, 30.) == 0.;
    out.setRotation(mark * DEG);
    out.path({ { { 0., -RADIUS }, { 0., -RADIUS - (is_major ? 20. : 10.) } } });
  }
  out.setRotation(-roll);
  const auto tip = Point{ 0., -RADIUS + 3. };
  const auto right = Point{ 10., -RADIUS + 21. };
  const auto left = Point{ -10., -RADIUS + 21. };
  out.fill({ { tip, right, left } }, WHITE);
  out.path({ { tip, right, left, tip } });
  out.setRotation(0.);
}

//-------------------------------------------------------------------------------------------------
/// Vertical scale that moves past a box with the current value, every fifth mark labelled
/// @param minimum Lowest mark
void drawTape(Drawing& out, Side side, double value, int minimum) {
  static constexpr auto PIXELS_PER_UNIT = 10.;
  static constexpr auto LABEL_STEP = 5;
  static constexpr auto BOX_HALF_HEIGHT = 16.;
  static constexpr auto BOX_WIDTH = TAPE_WIDTH - 18.;
  const auto direction = (side == Side::Left) ? -1. : 1.;
  const auto at = [direction](double outward, double down) -> Point {
    return { .x = direction * (TAPE_X + outward), .y = down };
  };

  out.path({ { at(0., -TAPE_HALF_HEIGHT), at(0., TAPE_HALF_HEIGHT) } });
  static constexpr auto RANGE = TAPE_HALF_HEIGHT / PIXELS_PER_UNIT;
  const auto first = std::max(static_cast<int>(std::ceil(value - RANGE)), minimum);
  for (auto mark = first; mark <= value + RANGE; ++mark) {
    const auto offset = (value - mark) * PIXELS_PER_UNIT;
    const auto is_labelled = (mark % LABEL_STEP) == 0;
    out.path({ { at(0., offset), at(is_labelled ? 14. : 7., offset) } });
    // Labels are whole, or not there
    const auto has_room = (std::abs(offset) > BOX_HALF_HEIGHT + SCALE_TEXT_HEIGHT) &&
                          (std::abs(offset) < TAPE_HALF_HEIGHT - (SCALE_TEXT_HEIGHT / 2.));
    if (is_labelled && has_room) {
      out.text(at(22., offset), std::to_string(mark),
               (side == Side::Left) ? Align::Right : Align::Left);
    }
  }
  const auto box = std::array{
    at(0., 0.),
    at(18., -BOX_HALF_HEIGHT),
    at(18. + BOX_WIDTH, -BOX_HALF_HEIGHT),
    at(18. + BOX_WIDTH, BOX_HALF_HEIGHT),
    at(18., BOX_HALF_HEIGHT),
    at(0., 0.),
  };
  out.fill(box, BLACK);
  out.path(box);
  out.text(at(18. + (BOX_WIDTH / 2.), 0.), std::format("{:.1f}", value), Align::Centre,
           READOUT_SIZE);
}

//-------------------------------------------------------------------------------------------------
/// A bar that grows up or down from the middle of a fixed scale, and the value below it
void drawVerticalSpeed(Drawing& out, double speed) {
  static constexpr auto SCALE_X = VERTICAL_SPEED_X + 18.;
  static constexpr auto PIXELS_PER_UNIT = 38.;
  static constexpr auto MAX = 5;
  for (auto mark = -MAX; mark <= MAX; ++mark) {
    const auto offset = mark * PIXELS_PER_UNIT;
    out.path({ { { SCALE_X, offset }, { SCALE_X + ((mark == 0) ? 20. : 10.), offset } } });
  }
  const auto end = -std::clamp(speed, -1. * MAX, 1. * MAX) * PIXELS_PER_UNIT;
  fillBox(out, { SCALE_X - 12., std::min(0., end) }, { SCALE_X - 2., std::max(0., end) }, WHITE);
  const auto rounded = (std::round(speed * 10.) / 10.) + 0.;  // + 0 turns -0 into 0
  out.text({ VERTICAL_SPEED_X + VERTICAL_SPEED_WIDTH, TAPE_HALF_HEIGHT + 22. },
           std::format("VS {:+.1f} M/S", rounded), Align::Right);
}

//-------------------------------------------------------------------------------------------------
/// Horizontal scale that moves past a box with the current heading
/// @param heading From north (rad)
void drawHeading(Drawing& out, double heading) {
  static constexpr auto PIXELS_PER_DEGREE = 8.;
  static constexpr auto STEP = 5;
  static constexpr auto LABEL_STEP = 10;
  static constexpr auto RANGE = HEADING_HALF_WIDTH / PIXELS_PER_DEGREE;
  // Marks may be below 0 or above 360 degrees
  const auto label = [](int mark) -> std::string {
    switch (const auto degrees = (mark + 360) % 360) {
      case 0:
        return "N";
      case 90:
        return "E";
      case 180:
        return "S";
      case 270:
        return "W";
      default:
        return std::format("{:02}", degrees / LABEL_STEP);
    }
  };

  const auto degrees = std::fmod((heading / DEG) + 360., 360.);
  out.path({ { { -HEADING_HALF_WIDTH, HEADING_Y }, { HEADING_HALF_WIDTH, HEADING_Y } } });
  const auto first = static_cast<int>(std::ceil((degrees - RANGE) / STEP)) * STEP;
  for (auto mark = first; mark <= degrees + RANGE; mark += STEP) {
    const auto offset = (mark - degrees) * PIXELS_PER_DEGREE;
    const auto is_labelled = (mark % LABEL_STEP) == 0;
    out.path({ { { offset, HEADING_Y }, { offset, HEADING_Y + (is_labelled ? 10. : 5.) } } });
    if (is_labelled && (std::abs(offset) < HEADING_HALF_WIDTH - SCALE_TEXT_HEIGHT)) {
      out.text({ offset, HEADING_Y + 24. }, label(mark), Align::Centre);
    }
  }
  out.path({ {
      { 0., HEADING_Y },
      { -7., HEADING_Y - 7. },
      { -36., HEADING_Y - 7. },
      { -36., HEADING_Y - 36. },
      { 36., HEADING_Y - 36. },
      { 36., HEADING_Y - 7. },
      { 7., HEADING_Y - 7. },
      { 0., HEADING_Y },
  } });
  out.text({ 0., HEADING_Y - 21.5 }, std::format("{:03}", std::lround(degrees) % 360),
           Align::Centre, READOUT_SIZE);
}

}  // namespace

//-------------------------------------------------------------------------------------------------
void drawHud(Drawing& out, const std::optional<nav_interface::Estimate>& estimate) {
  drawPanels(out);
  if (!estimate) {
    drawFlags(out);
    return;
  }
  const auto euler = nav_interface::eulerAngles(estimate->attitude.matrix());
  const auto& velocity = estimate->velocity.coordinates();
  static constexpr auto NO_MINIMUM = std::numeric_limits<int>::min();

  drawAttitude(out, euler);
  drawBank(out, euler.roll);
  drawHeading(out, euler.yaw);
  drawTape(out, Side::Left, std::hypot(velocity(0), velocity(1)), 0);
  drawTape(out, Side::Right, estimate->position.altitude, NO_MINIMUM);
  drawVerticalSpeed(out, -velocity(2));
}

}  // namespace grape::nav_display

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,modernize-use-designated-initializers)
