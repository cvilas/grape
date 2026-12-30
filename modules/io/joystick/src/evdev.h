//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <algorithm>
#include <array>
#include <climits>   // for CHAR_BIT
#include <concepts>  // for invocable
#include <cstddef>
#include <cstdint>
#include <span>

#include <linux/input-event-codes.h>
#include <linux/input.h>

#include "grape/compiler_attributes.h"
#include "grape/joystick/controls.h"

// Interpretation of codes and values reported by the Linux input subsystem

namespace grape::joystick {

//=================================================================================================
/// Mimics std::bitset but provides a subset of functionality
template <std::size_t N>
class BitSet {
public:
  /// @return true if bit at index is set
  [[nodiscard]] constexpr auto check(std::size_t index) const -> bool {
    const auto byte_idx = index / CHAR_BIT;
    const auto bit_idx = index % CHAR_BIT;
    return ((data_.at(byte_idx) & (1U << bit_idx)) != 0);
  }

  /// @return Direct access to internal buffer
  [[nodiscard]] constexpr auto data() GRAPE_LIFETIMEBOUND -> std::uint8_t* {
    return data_.data();
  }

  /// @return size of internal buffer
  [[nodiscard]] constexpr auto length() const -> std::size_t {
    return data_.size();
  }

private:
  static constexpr auto STORAGE_BYTES = (N + CHAR_BIT - 1U) / CHAR_BIT;
  std::array<std::uint8_t, STORAGE_BYTES> data_{};
};

//-------------------------------------------------------------------------------------------------
[[nodiscard]] constexpr auto toAxisId(unsigned int code) -> ControlId {
  switch (code) {
      // clang-format off
    case ABS_X              : return ControlId::AxisX ;
    case ABS_Y              : return ControlId::AxisY ;
    case ABS_Z              : return ControlId::AxisZ ;
    case ABS_RX             : return ControlId::AxisRx ;
    case ABS_RY             : return ControlId::AxisRy ;
    case ABS_RZ             : return ControlId::AxisRz ;
    case ABS_THROTTLE       : return ControlId::AxisThrottle ;
    case ABS_RUDDER         : return ControlId::AxisRudder ;
    case ABS_WHEEL          : return ControlId::AxisWheel ;
    case ABS_GAS            : return ControlId::AxisGas ;
    case ABS_BRAKE          : return ControlId::AxisBrake ;
    case ABS_HAT0X          : return ControlId::AxisHat0X ;
    case ABS_HAT0Y          : return ControlId::AxisHat0Y ;
    case ABS_HAT1X          : return ControlId::AxisHat1X ;
    case ABS_HAT1Y          : return ControlId::AxisHat1Y ;
    case ABS_HAT2X          : return ControlId::AxisHat2X ;
    case ABS_HAT2Y          : return ControlId::AxisHat2Y ;
    case ABS_HAT3X          : return ControlId::AxisHat3X ;
    case ABS_HAT3Y          : return ControlId::AxisHat3Y ;
    default: return ControlId::Unknown;
      // clang-format on
  }
}

//-------------------------------------------------------------------------------------------------
[[nodiscard]] constexpr auto toButtonId(unsigned int code) -> ControlId {
  switch (code) {
      // clang-format off
    case KEY_ENTER          : return ControlId::KeyEnter ;
    case KEY_UP             : return ControlId::KeyUp ;
    case KEY_LEFT           : return ControlId::KeyLeft ;
    case KEY_RIGHT          : return ControlId::KeyRight ;
    case KEY_DOWN           : return ControlId::KeyDown ;
    case KEY_BACK           : return ControlId::KeyBack ;
    case BTN_0              : return ControlId::Button0 ;
    case BTN_1              : return ControlId::Button1 ;
    case BTN_2              : return ControlId::Button2 ;
    case BTN_3              : return ControlId::Button3 ;
    case BTN_4              : return ControlId::Button4 ;
    case BTN_5              : return ControlId::Button5 ;
    case BTN_6              : return ControlId::Button6 ;
    case BTN_7              : return ControlId::Button7 ;
    case BTN_8              : return ControlId::Button8 ;
    case BTN_9              : return ControlId::Button9 ;
    case BTN_DPAD_UP        : return ControlId::ButtonDpadUp ;
    case BTN_DPAD_DOWN      : return ControlId::ButtonDpadDown ;
    case BTN_DPAD_LEFT      : return ControlId::ButtonDpadLeft ;
    case BTN_DPAD_RIGHT     : return ControlId::ButtonDpadRight ;
    case BTN_LEFT           : return ControlId::ButtonLeft ;
    case BTN_RIGHT          : return ControlId::ButtonRight ;
    case BTN_MIDDLE         : return ControlId::ButtonMiddle ;
    case BTN_SIDE           : return ControlId::ButtonSide ;
    case BTN_EXTRA          : return ControlId::ButtonExtra ;
    case BTN_FORWARD        : return ControlId::ButtonForward ;
    case BTN_BACK           : return ControlId::ButtonBack ;
    case BTN_TASK           : return ControlId::ButtonTask ;
    case BTN_TRIGGER        : return ControlId::ButtonTrigger ;
    case BTN_TRIGGER_HAPPY1 : return ControlId::ButtonTriggerHappy1 ;
    case BTN_TRIGGER_HAPPY2 : return ControlId::ButtonTriggerHappy2 ;
    case BTN_TRIGGER_HAPPY3 : return ControlId::ButtonTriggerHappy3 ;
    case BTN_TRIGGER_HAPPY4 : return ControlId::ButtonTriggerHappy4 ;
    case BTN_TRIGGER_HAPPY5 : return ControlId::ButtonTriggerHappy5 ;
    case BTN_TRIGGER_HAPPY6 : return ControlId::ButtonTriggerHappy6 ;
    case BTN_THUMB          : return ControlId::ButtonThumb ;
    case BTN_THUMB2         : return ControlId::ButtonThumb2 ;
    case BTN_TOP            : return ControlId::ButtonTop ;
    case BTN_TOP2           : return ControlId::ButtonTop2 ;
    case BTN_PINKIE         : return ControlId::ButtonPinkie ;
    case BTN_BASE           : return ControlId::ButtonBase ;
    case BTN_BASE2          : return ControlId::ButtonBase2 ;
    case BTN_BASE3          : return ControlId::ButtonBase3 ;
    case BTN_BASE4          : return ControlId::ButtonBase4 ;
    case BTN_BASE5          : return ControlId::ButtonBase5 ;
    case BTN_BASE6          : return ControlId::ButtonBase6 ;
    case (BTN_BASE6+1)      : return ControlId::ButtonBase7 ; //unofficial extensions
    case (BTN_BASE6+2)      : return ControlId::ButtonBase8 ; // ..
    case (BTN_BASE6+3)      : return ControlId::ButtonBase9 ; // ..
    case BTN_DEAD           : return ControlId::ButtonDead ;
    case BTN_A              : return ControlId::ButtonA ;
    case BTN_B              : return ControlId::ButtonB ;
    case BTN_C              : return ControlId::ButtonC ;
    case BTN_X              : return ControlId::ButtonX ;
    case BTN_Y              : return ControlId::ButtonY ;
    case BTN_Z              : return ControlId::ButtonZ ;
    case BTN_TL             : return ControlId::ButtonTL ;
    case BTN_TR             : return ControlId::ButtonTR ;
    case BTN_TL2            : return ControlId::ButtonTL2 ;
    case BTN_TR2            : return ControlId::ButtonTR2 ;
    case BTN_SELECT         : return ControlId::ButtonSelect ;
    case BTN_START          : return ControlId::ButtonStart ;
    case BTN_MODE           : return ControlId::ButtonMode ;
    case BTN_THUMBL         : return ControlId::ButtonThumbL ;
    case BTN_THUMBR         : return ControlId::ButtonThumbR ;
    case BTN_WHEEL          : return ControlId::ButtonWheel ;
    case BTN_GEAR_UP        : return ControlId::ButtonGearUp;
    default: return ControlId::Unknown;
      // clang-format on
  }
}

//=================================================================================================
/// Scales raw axis values to the range [-1, 1]
class AxisScale {
public:
  constexpr AxisScale() = default;
  constexpr AxisScale(std::int32_t min, std::int32_t max)
    : half_range_((static_cast<float>(max) - static_cast<float>(min)) * HALF)
    , center_(static_cast<float>(min) + half_range_) {
  }

  [[nodiscard]] constexpr auto operator()(std::int32_t value) const -> float {
    if (half_range_ == 0.F) {
      return 0.F;
    }
    return std::clamp((static_cast<float>(value) - center_) / half_range_, -1.F, 1.F);
  }

private:
  static constexpr auto HALF = 0.5F;
  float half_range_{};
  float center_{};
};

//-------------------------------------------------------------------------------------------------
/// Calls the handler for each pending event. Removes an event before handling it, so that the rest
/// remain pending if the handler throws
constexpr void drain(std::span<const input_event>& pending,
                     std::invocable<const input_event&> auto&& handler) {
  while (not pending.empty()) {
    const auto& event = pending.front();
    pending = pending.subspan(1);
    handler(event);
  }
}

}  // namespace grape::joystick
