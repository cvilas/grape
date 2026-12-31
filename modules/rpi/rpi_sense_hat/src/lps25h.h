//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include "device.h"

//=================================================================================================
/// LPS25HB registers and conversions (from ST DocID027112)
namespace grape::rpi::sense_hat::lps25h {

static constexpr auto ADDR = DevAddr{ 0x5C };
static constexpr std::uint8_t ID = 0xBD;

static constexpr auto CTRL_REG1 = RegAddr{ 0x20 };
static constexpr auto PRESS_OUT = RegAddr{ 0x28U | AUTO_INC };
static constexpr auto TEMP_OUT = RegAddr{ 0x2BU | AUTO_INC };

/// CTRL_REG1 values
static constexpr std::uint8_t POWER_DOWN = 0x00;
static constexpr std::uint8_t CFG_25HZ = 0xC4;  //!< Power on, 25 Hz, block data update

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

/// Convert raw pressure, which is positive over the operating range (260 to 1260 hPa)
[[nodiscard]] constexpr auto pressureHpa(const std::array<std::uint8_t, 3>& raw) -> float {
  const auto [xl, lo, hi] = raw;
  return static_cast<float>(xl + (lo * 256) + (hi * 65536)) / 4096.F;
}

/// Convert raw temperature (ST Technical Note TN1228)
[[nodiscard]] constexpr auto temperatureCelsius(std::int16_t raw) -> float {
  return 42.5F + (static_cast<float>(raw) / 480.F);
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace grape::rpi::sense_hat::lps25h
