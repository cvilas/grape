//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdarg>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <span>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <sys/ioctl.h>

#include "grape/exception.h"
#include "grape/rpi/sense_hat/display.h"
#include "grape/rpi/sense_hat/humidity_sensor.h"
#include "grape/rpi/sense_hat/inertial_sensor.h"
#include "grape/rpi/sense_hat/pressure_sensor.h"

namespace {

// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)

using namespace grape::rpi::sense_hat;

constexpr auto ACCEL_GYRO = 0x6AU;
constexpr auto MAG = 0x1CU;
constexpr auto HUMIDITY = 0x5FU;
constexpr auto PRESSURE = 0x5CU;

//=================================================================================================
/// Simulates the registers of devices on the bus. Sensors open BUS, and their transactions arrive
/// at the definition of ioctl() below.
class FakeBus {
public:
  static constexpr auto BUS = "/dev/null";

  /// Restores all devices to their initial state
  static void reset() {
    s_devices = {};
    s_failing.reset();
    s_is_read_only = false;
    set(ACCEL_GYRO, 0x0F, { 0x68 });
    set(MAG, 0x0F, { 0x3D });
    set(HUMIDITY, 0x0F, { 0xBC });
    set(PRESSURE, 0x0F, { 0xBD });
  }

  /// Makes transactions with a device fail
  static void setFailing(std::optional<std::uint32_t> dev) {
    s_failing = dev;
  }

  /// Makes register writes fail on all devices
  static void setReadOnly(bool is_read_only) {
    s_is_read_only = is_read_only;
  }

  static void set(std::uint32_t dev, std::uint32_t reg,
                  std::initializer_list<std::uint8_t> values) {
    std::ranges::copy(values, std::next(s_devices.at(dev).begin(), reg));
  }

  /// Sets consecutive little-endian 16-bit registers
  static void set16(std::uint32_t dev, std::uint32_t reg, std::initializer_list<int> values) {
    for (const auto value : values) {
      const auto bits = static_cast<std::uint32_t>(value);
      set(dev, reg, { static_cast<std::uint8_t>(bits), static_cast<std::uint8_t>(bits >> 8U) });
      reg += 2;
    }
  }

  static auto get(std::uint32_t dev, std::uint32_t reg) -> std::uint32_t {
    return s_devices.at(dev).at(reg);
  }

  static auto transfer(std::span<const i2c_msg> msgs) -> bool {
    auto reg = 0U;
    auto is_auto_inc = false;
    for (const auto& msg : msgs) {
      if (msg.addr == s_failing) {
        return false;
      }
      auto& regs = s_devices.at(msg.addr);
      const auto data = std::span(msg.buf, msg.len);
      if ((msg.flags & I2C_M_RD) == 0U) {
        if (s_is_read_only and data.size() > 1) {
          return false;
        }
        reg = data.front() & 0x7FU;
        is_auto_inc =
            (msg.addr == ACCEL_GYRO) ? (regs.at(0x22) & 0x04U) != 0U : (data.front() & 0x80U) != 0U;
        std::ranges::copy(data.subspan(1), std::next(regs.begin(), reg));
        continue;
      }
      for (auto& byte : data) {
        byte = regs.at(reg);
        if (is_auto_inc) {
          // Accelerometer data follows gyroscope data
          reg = (msg.addr == ACCEL_GYRO and reg == 0x1D) ? 0x28 : reg + 1;
        }
      }
    }
    return true;
  }

private:
  using Registers = std::array<std::uint8_t, 128>;
  // NOLINTBEGIN(cppcoreguidelines-avoid-non-const-global-variables)
  static inline auto s_devices = std::array<Registers, 128>{};
  static inline auto s_failing = std::optional<std::uint32_t>{};
  static inline auto s_is_read_only = false;
  // NOLINTEND(cppcoreguidelines-avoid-non-const-global-variables)
};

}  // namespace

//-------------------------------------------------------------------------------------------------
/// Takes the place of the C library function in this process
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters,bugprone-exception-escape,cert-dcl50-cpp,cppcoreguidelines-pro-type-vararg,modernize-avoid-variadic-functions)
extern "C" auto ioctl(int fd, unsigned long request, ...) noexcept -> int {
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
  if (::fcntl(fd, F_GETFD) < 0) {  // file is closed
    return -1;
  }
  if (request != I2C_RDWR) {
    errno = ENOTTY;
    return -1;
  }
  // NOLINTBEGIN(cppcoreguidelines-pro-type-vararg,cppcoreguidelines-pro-bounds-array-to-pointer-decay)
  va_list args;
  va_start(args, request);
  const auto* const rdwr = va_arg(args, const i2c_rdwr_ioctl_data*);
  va_end(args);
  // NOLINTEND(cppcoreguidelines-pro-type-vararg,cppcoreguidelines-pro-bounds-array-to-pointer-decay)
  if (not FakeBus::transfer({ rdwr->msgs, rdwr->nmsgs })) {
    errno = EREMOTEIO;
    return -1;
  }
  return static_cast<int>(rdwr->nmsgs);
}

namespace {

//-------------------------------------------------------------------------------------------------
static_assert(Display::transform({ .r = 255, .g = 0, .b = 0 }).value == 0xF800);
static_assert(Display::transform({ .r = 0, .g = 255, .b = 0 }).value == 0x07E0);
static_assert(Display::transform({ .r = 0, .g = 0, .b = 255 }).value == 0x001F);

//-------------------------------------------------------------------------------------------------
template <typename Sensor>
void checkConstructionFailures(std::uint32_t dev) {
  FakeBus::reset();
  CHECK_THROWS_AS(Sensor({ .i2c_bus = "/dev/does_not_exist" }), grape::Exception);
  FakeBus::setFailing(dev);
  CHECK_THROWS_AS(Sensor({ .i2c_bus = FakeBus::BUS }), grape::Exception);
  FakeBus::setFailing({});
  FakeBus::setReadOnly(true);
  CHECK_THROWS_AS(Sensor({ .i2c_bus = FakeBus::BUS }), grape::Exception);
  FakeBus::setReadOnly(false);
  FakeBus::set(dev, 0x0F, { 0x01 });
  CHECK_THROWS_AS(Sensor({ .i2c_bus = FakeBus::BUS }), grape::Exception);
}

TEST_CASE("Sensors that are missing or not as expected are rejected", "[sense_hat]") {
  checkConstructionFailures<InertialSensor>(ACCEL_GYRO);
  checkConstructionFailures<InertialSensor>(MAG);
  checkConstructionFailures<HumiditySensor>(HUMIDITY);
  checkConstructionFailures<PressureSensor>(PRESSURE);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Sensors are configured on construction and powered down on destruction", "[sense_hat]") {
  FakeBus::reset();
  {
    const auto imu = InertialSensor({ .i2c_bus = FakeBus::BUS });
    CHECK(FakeBus::get(ACCEL_GYRO, 0x10) == 0xA0);  // 476 Hz
    CHECK(FakeBus::get(ACCEL_GYRO, 0x20) == 0xA0);  // 476 Hz
    CHECK(FakeBus::get(ACCEL_GYRO, 0x22) == 0x44);  // block data update, auto-increment
    CHECK(FakeBus::get(MAG, 0x20) == 0xFC);         // 80 Hz
    CHECK(FakeBus::get(MAG, 0x21) == 0x00);         // +/-4 gauss
    CHECK(FakeBus::get(MAG, 0x22) == 0x00);         // continuous
    CHECK(FakeBus::get(MAG, 0x23) == 0x0C);         // Z ultra-high performance
    CHECK(FakeBus::get(MAG, 0x24) == 0x40);         // block data update

    const auto humidity = HumiditySensor({ .i2c_bus = FakeBus::BUS });
    CHECK(FakeBus::get(HUMIDITY, 0x20) == 0x87);  // on, block data update, 12.5 Hz

    const auto pressure = PressureSensor({ .i2c_bus = FakeBus::BUS });
    CHECK(FakeBus::get(PRESSURE, 0x20) == 0xC4);  // on, 25 Hz, block data update
  }
  CHECK(FakeBus::get(ACCEL_GYRO, 0x10) == 0x00);
  CHECK(FakeBus::get(ACCEL_GYRO, 0x20) == 0x00);
  CHECK(FakeBus::get(MAG, 0x22) == 0x03);
  CHECK(FakeBus::get(HUMIDITY, 0x20) == 0x00);
  CHECK(FakeBus::get(PRESSURE, 0x20) == 0x00);
}

//-------------------------------------------------------------------------------------------------
void checkEqual(const Vec3<std::int16_t>& vec, const std::array<int, 3>& expected) {
  CHECK(std::array<int, 3>{ vec.x, vec.y, vec.z } == expected);
}

TEST_CASE("IMU samples are decoded", "[sense_hat]") {
  FakeBus::reset();
  auto imu = InertialSensor({ .i2c_bus = FakeBus::BUS });
  FakeBus::set16(ACCEL_GYRO, 0x18, { -1, 256, -32768 });
  FakeBus::set16(ACCEL_GYRO, 0x28, { 32767, -300, 5 });
  FakeBus::set16(MAG, 0x28, { 765, -661, -5562 });

  const auto sample = imu.read();
  REQUIRE(sample);
  checkEqual(sample->gyro, { -1, 256, -32768 });
  checkEqual(sample->accel, { 32767, -300, 5 });
  checkEqual(sample->mag, { 765, -661, -5562 });
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Repeated IMU samples are flagged", "[sense_hat]") {
  FakeBus::reset();
  auto imu = InertialSensor({ .i2c_bus = FakeBus::BUS });
  const auto is_updated = [&imu] {
    const auto sample = imu.read();
    REQUIRE(sample);
    return sample->inertial_updated;
  };
  FakeBus::set16(ACCEL_GYRO, 0x18, { 0, 0, 1 });
  CHECK(is_updated());
  CHECK_FALSE(is_updated());
  FakeBus::set16(ACCEL_GYRO, 0x28, { 0, 0, 1 });
  CHECK(is_updated());
  CHECK_FALSE(is_updated());
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Magnetometer is read on every sixth sample", "[sense_hat]") {
  FakeBus::reset();
  auto imu = InertialSensor({ .i2c_bus = FakeBus::BUS });
  for (auto i = 0; i < 12; ++i) {
    FakeBus::set16(MAG, 0x28, { i + 1, 0, 0 });
    const auto sample = imu.read();
    REQUIRE(sample);
    CHECK(sample->mag_updated == (i % 6 == 0));
    CHECK(sample->mag.x == i - (i % 6) + 1);
  }

  // A failed read is retried on the next sample
  FakeBus::setFailing(MAG);
  CHECK_FALSE(imu.read());
  FakeBus::setFailing({});
  FakeBus::set16(MAG, 0x28, { 100, 0, 0 });
  const auto sample = imu.read();
  REQUIRE(sample);
  CHECK(sample->mag_updated);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Humidity and temperature are interpolated between calibration points", "[sense_hat]") {
  FakeBus::reset();
  // 20% at -1000 and 70% at 9000. 33 degC at -100 and 65 degC at 900, which need more than 8 bits.
  FakeBus::set(HUMIDITY, 0x30, { 40, 140, 0x08, 0x08, 0, 0x09 });
  FakeBus::set16(HUMIDITY, 0x36, { -1000, 0, 9000, -100, 900 });
  const auto sensor = HumiditySensor({ .i2c_bus = FakeBus::BUS });
  FakeBus::set(HUMIDITY, 0x27, { 0x03 });

  // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
  const auto check = [&sensor](int raw_humidity, int raw_temperature, float percent,
                               float celsius) {
    FakeBus::set16(HUMIDITY, 0x28, { raw_humidity, raw_temperature });
    const auto sample = sensor.read();
    REQUIRE(sample);
    CHECK(sample->relative_humidity_percent == Catch::Approx(percent));
    CHECK(sample->temperature_celsius == Catch::Approx(celsius));
  };
  check(-1000, -100, 20.F, 33.F);
  check(9000, 900, 70.F, 65.F);
  check(4000, 400, 45.F, 49.F);
  check(20000, -1100, 100.F, 1.F);  // humidity is limited to the valid range
  check(-20000, 0, 0.F, 36.2F);
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Pressure and temperature are converted", "[sense_hat]") {
  FakeBus::reset();
  const auto sensor = PressureSensor({ .i2c_bus = FakeBus::BUS });
  FakeBus::set(PRESSURE, 0x27, { 0x03 });
  FakeBus::set(PRESSURE, 0x28, { 0x80, 0x54, 0x3F });  // 1013.28125 * 4096
  FakeBus::set16(PRESSURE, 0x2B, { -8400 });

  const auto sample = sensor.read();
  REQUIRE(sample);
  CHECK(sample->pressure_hpa == Catch::Approx(1013.28125F));
  CHECK(sample->temperature_celsius == Catch::Approx(25.F));
}

//-------------------------------------------------------------------------------------------------
TEST_CASE("Reads fail unless both outputs have new data", "[sense_hat]") {
  FakeBus::reset();
  const auto pressure = PressureSensor({ .i2c_bus = FakeBus::BUS });
  FakeBus::set(PRESSURE, 0x27, { 0x01 });
  CHECK_FALSE(pressure.read());
  FakeBus::set(PRESSURE, 0x27, { 0x02 });
  CHECK_FALSE(pressure.read());

  const auto humidity = HumiditySensor({ .i2c_bus = FakeBus::BUS });
  CHECK_FALSE(humidity.read());
}

// NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

}  // namespace
