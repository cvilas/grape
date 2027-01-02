//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/rpi/sense_hat/i2c_bus.h"

#include <cerrno>
#include <system_error>

#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace grape::rpi::sense_hat {

namespace {

/// How long a transfer may take, in units of 10 ms. The longest on this bus, a frame of the LED
/// matrix, takes 5 ms. The kernel's default is 1 s: a transfer that hangs would stop all sampling
/// for as long.
constexpr auto TRANSFER_TIMEOUT = 2UL;

//-------------------------------------------------------------------------------------------------
/// Performs all messages in a single bus transaction
auto transfer(int fd, std::span<i2c_msg> msgs) -> std::expected<void, Error> {
  auto rdwr = i2c_rdwr_ioctl_data{
    .msgs = msgs.data(),
    .nmsgs = static_cast<std::uint32_t>(msgs.size()),
  };
  if (::ioctl(fd, I2C_RDWR, &rdwr) < 0) {  // NOLINT(cppcoreguidelines-pro-type-vararg)
    const auto err = std::error_code(errno, std::system_category());
    return std::unexpected(Error{ "(ioctl(I2C_RDWR)) ", err.message() });
  }
  return {};
}

}  // namespace

//-------------------------------------------------------------------------------------------------
auto I2CBus::open(const std::filesystem::path& bus) -> std::expected<I2CBus, Error> {
  const auto fd = ::open(bus.c_str(), O_RDWR);  // NOLINT(cppcoreguidelines-pro-type-vararg)
  if (fd < 0) {
    const auto err = std::error_code(errno, std::system_category());
    return std::unexpected(Error{ "(::open(", bus.native(), ")) ", err.message() });
  }
  auto i2c = I2CBus(fd);
  // Applies to every user of the bus, including the kernel's LED matrix driver
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
  if (::ioctl(fd, I2C_TIMEOUT, TRANSFER_TIMEOUT) < 0) {
    const auto err = std::error_code(errno, std::system_category());
    return std::unexpected(Error{ "(ioctl(I2C_TIMEOUT)) ", err.message() });
  }
  return i2c;
}

//-------------------------------------------------------------------------------------------------
auto I2CBus::write(DevAddr dev_addr, RegAddr reg, std::uint8_t value) const
    -> std::expected<void, Error> {
  auto buf = std::array{ std::to_underlying(reg), value };
  auto msg = i2c_msg{
    .addr = std::to_underlying(dev_addr),
    .flags = 0,
    .len = buf.size(),
    .buf = buf.data(),
  };
  return transfer(fd_, { &msg, 1 });
}

//-------------------------------------------------------------------------------------------------
auto I2CBus::readBytes(DevAddr dev_addr, RegAddr reg, std::span<std::uint8_t> data) const
    -> std::expected<void, Error> {
  const auto addr = std::to_underlying(dev_addr);
  auto reg_buf = std::to_underlying(reg);
  auto msgs = std::array{
    i2c_msg{
        .addr = addr,
        .flags = 0,
        .len = 1,
        .buf = &reg_buf,
    },
    i2c_msg{
        .addr = addr,
        .flags = I2C_M_RD,
        .len = static_cast<std::uint16_t>(data.size()),
        .buf = data.data(),
    },
  };
  return transfer(fd_, msgs);
}

//-------------------------------------------------------------------------------------------------
I2CBus::~I2CBus() {
  if (fd_ >= 0) {
    ::close(fd_);
  }
}

}  // namespace grape::rpi::sense_hat
