//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/rpi/sense_hat/humidity_sensor.h"

#include <format>
#include <tuple>
#include <utility>

#include "grape/exception.h"
#include "hts221.h"

namespace grape::rpi::sense_hat {

//=================================================================================================
struct HumiditySensor::Impl {
  I2CBus bus;
  hts221::Calibration calibration;
};

//-------------------------------------------------------------------------------------------------
HumiditySensor::HumiditySensor(const Config& config) {
  auto bus = openBus(config.i2c_bus);
  verifyIdentity(bus, hts221::ADDR, hts221::ID);

  const auto raw = bus.read<hts221::RawCalibration>(hts221::ADDR, hts221::CALIBRATION);
  if (not raw) {
    panic<Exception>(std::format("Error reading calibration: {}", raw.error().message()));
  }
  configure(bus, hts221::ADDR, hts221::CTRL_REG1, hts221::CFG_12HZ);
  impl_ = std::make_unique<Impl>(std::move(bus), hts221::Calibration(*raw));
}

//-------------------------------------------------------------------------------------------------
// NOLINTNEXTLINE(bugprone-exception-escape): write() throws only if out of memory
HumiditySensor::~HumiditySensor() {
  std::ignore = impl_->bus.write(hts221::ADDR, hts221::CTRL_REG1, hts221::POWER_DOWN);
}

//-------------------------------------------------------------------------------------------------
auto HumiditySensor::read() const -> std::expected<Measurement, Error> {
  if (const auto rc = waitForData(impl_->bus, hts221::ADDR); not rc) {
    return std::unexpected(rc.error());
  }
  const auto raw = impl_->bus.read<hts221::RawData>(hts221::ADDR, hts221::DATA_OUT);
  if (not raw) {
    return std::unexpected(raw.error());
  }
  return Measurement{
    .timestamp = std::chrono::steady_clock::now(),
    .relative_humidity_percent = impl_->calibration.relativeHumidityPercent(*raw),
    .temperature_celsius = impl_->calibration.temperatureCelsius(*raw),
  };
}

}  // namespace grape::rpi::sense_hat
