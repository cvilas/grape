//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <chrono>
#include <expected>
#include <filesystem>

#include "grape/error.h"
#include "grape/rpi/sense_hat/i2c_bus.h"

namespace grape::rpi::sense_hat {

//=================================================================================================
/// Interface to the pressure sensor in the Sense HAT v2
///
class PressureSensor {
public:
  struct Config {
    std::filesystem::path i2c_bus{ "/dev/i2c-1" };
  };

  struct Measurement {
    std::chrono::steady_clock::time_point timestamp;  //!< Time of reading
    float pressure_hpa{ 0.F };
    float temperature_celsius{ 0.F };
  };

  explicit PressureSensor(const Config& config);
  [[nodiscard]] auto read() const -> std::expected<Measurement, Error>;

  ~PressureSensor();
  PressureSensor(const PressureSensor&) = delete;
  PressureSensor(PressureSensor&&) = delete;
  auto operator=(const PressureSensor&) = delete;
  auto operator=(PressureSensor&&) = delete;

private:
  I2CBus bus_;
};

}  // namespace grape::rpi::sense_hat
