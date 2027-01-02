//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/rpi/sense_hat/pressure_sensor.h"

#include <tuple>

#include "grape/exception.h"
#include "lps25h.h"

namespace grape::rpi::sense_hat {

//-------------------------------------------------------------------------------------------------
PressureSensor::PressureSensor(const Config& config) : bus_(openBus(config.i2c_bus)) {
  verifyIdentity(bus_, lps25h::ADDR, lps25h::ID);
  configure(bus_, lps25h::ADDR, lps25h::CTRL_REG1, lps25h::CFG_25HZ);
}

//-------------------------------------------------------------------------------------------------
PressureSensor::~PressureSensor() {
  try {
    std::ignore = bus_.write(lps25h::ADDR, lps25h::CTRL_REG1, lps25h::POWER_DOWN);
  } catch (...) {
    Exception::print();
  }
}

//-------------------------------------------------------------------------------------------------
auto PressureSensor::read() const -> std::expected<Measurement, Error> {
  if (const auto rc = waitForData(bus_, lps25h::ADDR); not rc) {
    return std::unexpected(rc.error());
  }
  const auto pressure = bus_.read<std::array<std::uint8_t, 3>>(lps25h::ADDR, lps25h::PRESS_OUT);
  if (not pressure) {
    return std::unexpected(pressure.error());
  }
  const auto temperature = bus_.read<std::int16_t>(lps25h::ADDR, lps25h::TEMP_OUT);
  if (not temperature) {
    return std::unexpected(temperature.error());
  }
  return Measurement{
    .timestamp = std::chrono::steady_clock::now(),
    .pressure_hpa = lps25h::pressureHpa(*pressure),
    .temperature_celsius = lps25h::temperatureCelsius(*temperature),
  };
}

}  // namespace grape::rpi::sense_hat
