//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <type_traits>
#include <utility>

#include "grape/error.h"

namespace grape::rpi::sense_hat {

/// 7-bit I2C device address
enum class DevAddr : std::uint8_t {};

/// I2C register address
enum class RegAddr : std::uint8_t {};

//=================================================================================================
/// Interface to devices on an i2c bus
///
class I2CBus {
public:
  /// Open an I2C bus
  /// @param bus Path to I2C bus (e.g., "/dev/i2c-1")
  /// @return Bus handle on success, error on failure
  [[nodiscard]] static auto open(const std::filesystem::path& bus) -> std::expected<I2CBus, Error>;

  /// Write a device register
  /// @return Nothing on success, error on failure
  [[nodiscard]] auto write(DevAddr dev_addr, RegAddr reg, std::uint8_t value) const
      -> std::expected<void, Error>;

  /// Read consecutive device registers in a single transaction
  /// @tparam T Type matching the layout of the registers. Multi-byte integers are little-endian.
  /// @param dev_addr 7-bit I2C device address
  /// @param reg Address of the first register to read
  /// @return Register contents on success, error on failure
  template <typename T>
    requires std::is_trivially_copyable_v<T>
  [[nodiscard]] auto read(DevAddr dev_addr, RegAddr reg) const -> std::expected<T, Error> {
    static_assert(std::endian::native == std::endian::little);
    auto bytes = std::array<std::uint8_t, sizeof(T)>{};
    if (const auto rc = readBytes(dev_addr, reg, bytes); not rc) {
      return std::unexpected(rc.error());
    }
    return std::bit_cast<T>(bytes);
  }

  ~I2CBus();
  I2CBus(const I2CBus&) = delete;
  auto operator=(const I2CBus&) -> I2CBus& = delete;
  I2CBus(I2CBus&& other) noexcept : fd_(std::exchange(other.fd_, -1)) {
  }
  auto operator=(I2CBus&&) -> I2CBus& = delete;

private:
  explicit I2CBus(int fd) : fd_(fd) {
  }
  [[nodiscard]] auto readBytes(DevAddr dev_addr, RegAddr reg, std::span<std::uint8_t> data) const
      -> std::expected<void, Error>;

  int fd_{ -1 };
};

}  // namespace grape::rpi::sense_hat
