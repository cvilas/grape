//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include "grape/rpi/sense_hat/i2c_bus.h"

namespace grape::rpi::sense_hat {

/// Set in a register address to read consecutive registers. The LSM9DS1 accelerometer and gyroscope
/// use a control register bit instead.
static constexpr auto AUTO_INC = 0x80U;

/// Opens the bus. Panics on failure.
[[nodiscard]] auto openBus(const std::filesystem::path& bus) -> I2CBus;

/// Panics unless the device identifies itself as expected
void verifyIdentity(const I2CBus& bus, DevAddr dev_addr, std::uint8_t expected);

/// Writes a device register. Panics on failure.
void configure(const I2CBus& bus, DevAddr dev_addr, RegAddr reg, std::uint8_t value);

/// Waits until the HTS221 or LPS25HB has new data on both of its outputs
[[nodiscard]] auto waitForData(const I2CBus& bus, DevAddr dev_addr) -> std::expected<void, Error>;

}  // namespace grape::rpi::sense_hat
