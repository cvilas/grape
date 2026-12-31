//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "device.h"

#include <chrono>
#include <format>
#include <string>
#include <thread>

#include "grape/exception.h"

namespace grape::rpi::sense_hat {

//-------------------------------------------------------------------------------------------------
auto openBus(const std::filesystem::path& bus) -> I2CBus {
  auto maybe_bus = I2CBus::open(bus);
  if (not maybe_bus) {
    panic<Exception>(std::string(maybe_bus.error().message()));
  }
  return std::move(*maybe_bus);
}

//-------------------------------------------------------------------------------------------------
void verifyIdentity(const I2CBus& bus, DevAddr dev_addr, std::uint8_t expected) {
  static constexpr auto WHO_AM_I = RegAddr{ 0x0F };
  const auto id = bus.read<std::uint8_t>(dev_addr, WHO_AM_I);
  if (not id) {
    panic<Exception>(std::format("Error reading identity of device 0x{:02X}: {}",
                                 std::to_underlying(dev_addr), id.error().message()));
  }
  if (*id != expected) {
    panic<Exception>(std::format("Device 0x{:02X} has identity 0x{:02X} (expected 0x{:02X})",
                                 std::to_underlying(dev_addr), *id, expected));
  }
}

//-------------------------------------------------------------------------------------------------
void configure(const I2CBus& bus, DevAddr dev_addr, RegAddr reg, std::uint8_t value) {
  if (const auto rc = bus.write(dev_addr, reg, value); not rc) {
    panic<Exception>(std::format("Error writing register 0x{:02X} of device 0x{:02X}: {}",
                                 std::to_underlying(reg), std::to_underlying(dev_addr),
                                 rc.error().message()));
  }
}

//-------------------------------------------------------------------------------------------------
auto waitForData(const I2CBus& bus, DevAddr dev_addr) -> std::expected<void, Error> {
  static constexpr auto STATUS_REG = RegAddr{ 0x27 };
  static constexpr auto DATA_READY = 0x03U;  // one bit per output
  static constexpr auto POLL_INTERVAL = std::chrono::milliseconds(5);
  static constexpr auto MAX_POLLS = 40;

  for (auto i = 0; i < MAX_POLLS; ++i) {
    const auto status = bus.read<std::uint8_t>(dev_addr, STATUS_REG);
    if (not status) {
      return std::unexpected(status.error());
    }
    if ((*status & DATA_READY) == DATA_READY) {
      return {};
    }
    std::this_thread::sleep_for(POLL_INTERVAL);
  }
  return std::unexpected(Error{ "Timed out waiting for data" });
}

}  // namespace grape::rpi::sense_hat
