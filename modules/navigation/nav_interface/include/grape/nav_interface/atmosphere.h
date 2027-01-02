//=================================================================================================
// Copyright (C) 2027 GRAPE Contributors
//=================================================================================================

#pragma once

#include <cmath>

namespace grape::nav_interface {

/// @return Pressure altitude (m) of a static pressure (Pa) in the ISA standard atmosphere
/// (troposphere). Valid from about -500 m to 11 km.
[[nodiscard]] inline auto pressureAltitude(double static_pressure) -> double {
  // ISA troposphere: h = T0/L (1 - (p/p0)^(R L / g0))
  static constexpr auto SEA_LEVEL_PRESSURE = 101325.;    // Pa
  static constexpr auto SEA_LEVEL_TEMPERATURE = 288.15;  // K
  static constexpr auto LAPSE_RATE = 0.0065;             // K/m
  static constexpr auto EXPONENT = 0.190263;             // R L / g0
  return (SEA_LEVEL_TEMPERATURE / LAPSE_RATE) *
         (1. - std::pow(static_pressure / SEA_LEVEL_PRESSURE, EXPONENT));
}

}  // namespace grape::nav_interface
