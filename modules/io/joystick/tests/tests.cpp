//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <array>
#include <chrono>
#include <limits>
#include <span>
#include <stdexcept>
#include <variant>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <linux/input-event-codes.h>
#include <linux/input.h>

#include "evdev.h"
#include "grape/joystick/controls.h"
#include "grape/joystick/joystick.h"

namespace {

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

using namespace grape::joystick;

//-------------------------------------------------------------------------------------------------
// Axes and buttons have separate, overlapping codes
static_assert(toAxisId(ABS_X) == ControlId::AxisX);
static_assert(toAxisId(ABS_HAT3Y) == ControlId::AxisHat3Y);
static_assert(toAxisId(ABS_TOOL_WIDTH) == ControlId::Unknown);
static_assert(toButtonId(BTN_A) == ControlId::ButtonA);
static_assert(toButtonId(KEY_ENTER) == ControlId::KeyEnter);
static_assert(toButtonId(KEY_ESC) == ControlId::Unknown);

//-------------------------------------------------------------------------------------------------
constexpr auto isNear(float val1, float val2) -> bool {
  static constexpr auto TOLERANCE = 1e-6F;
  return (val1 - val2 < TOLERANCE) and (val2 - val1 < TOLERANCE);
}

static_assert(isNear(AxisScale(-100, 100)(0), 0.F));
static_assert(isNear(AxisScale(-100, 100)(50), 0.5F));
static_assert(isNear(AxisScale(0, 255)(0), -1.F));
static_assert(isNear(AxisScale(0, 255)(255), 1.F));
static_assert(isNear(AxisScale(-32768, 32767)(-32768), -1.F));
static_assert(isNear(AxisScale(-32768, 32767)(32767), 1.F));
static_assert(isNear(AxisScale(0, 10)(11), 1.F));
static_assert(isNear(AxisScale(5, 5)(5), 0.F));
static_assert(isNear(AxisScale()(5), 0.F));

using Int = std::numeric_limits<int>;
static_assert(isNear(AxisScale(Int::min(), Int::max())(Int::max()), 1.F));

//-------------------------------------------------------------------------------------------------
TEST_CASE("Failure to open a device is reported once", "[joystick]") {
  auto num_errors = 0;
  auto num_others = 0;
  auto js = Joystick([&](const Event& ev) {
    ++(std::holds_alternative<ErrorEvent>(ev) ? num_errors : num_others);
  });
  CHECK_FALSE(js.open("/dev/null"));  // not an input device
  CHECK(num_errors == 1);
  CHECK_FALSE(js.process(std::chrono::milliseconds(0)));
  CHECK(num_errors == 2);
  CHECK(num_others == 0);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Events are not lost if the handler throws", "[joystick]") {
  auto events = std::array<input_event, 3>{};
  events.at(0).value = 1;
  events.at(1).value = 2;
  events.at(2).value = 3;

  auto handled = std::vector<int>{};
  const auto handler = [&](const input_event& ev) {
    handled.push_back(ev.value);
    if (ev.value == 2) {
      throw std::runtime_error("");
    }
  };

  auto pending = std::span<const input_event>{ events };
  CHECK_THROWS_AS(drain(pending, handler), std::runtime_error);
  CHECK(handled == std::vector{ 1, 2 });
  drain(pending, handler);
  CHECK(handled == std::vector{ 1, 2, 3 });
  CHECK(pending.empty());
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
