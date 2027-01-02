//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/rpi/sense_hat/inertial_sensor.h"

#include <tuple>

#include "grape/exception.h"
#include "lsm9ds1.h"

namespace grape::rpi::sense_hat {

//-------------------------------------------------------------------------------------------------
InertialSensor::InertialSensor(const Config& config) : bus_(openBus(config.i2c_bus)) {
  using namespace lsm9ds1;
  verifyIdentity(bus_, ag::ADDR, ag::ID);
  verifyIdentity(bus_, mag::ADDR, mag::ID);

  configure(bus_, ag::ADDR, ag::CTRL_REG8, ag::BDU_ADD_INC);
  configure(bus_, ag::ADDR, ag::CTRL_REG1_G, ag::GYRO_476HZ_2000DPS);
  configure(bus_, ag::ADDR, ag::CTRL_REG6_XL, ag::ACCEL_476HZ_16G);

  configure(bus_, mag::ADDR, mag::CTRL_REG1_M, mag::CFG_80HZ_ULTRA);
  configure(bus_, mag::ADDR, mag::CTRL_REG2_M, mag::SCALE_4GAUSS);
  configure(bus_, mag::ADDR, mag::CTRL_REG3_M, mag::MODE_CONTINUOUS);
  configure(bus_, mag::ADDR, mag::CTRL_REG4_M, mag::Z_ULTRA_HIGH);
  configure(bus_, mag::ADDR, mag::CTRL_REG5_M, mag::BDU);
}

//-------------------------------------------------------------------------------------------------
InertialSensor::~InertialSensor() {
  using namespace lsm9ds1;
  try {
    std::ignore = bus_.write(ag::ADDR, ag::CTRL_REG1_G, ag::POWER_DOWN);
    std::ignore = bus_.write(ag::ADDR, ag::CTRL_REG6_XL, ag::POWER_DOWN);
    std::ignore = bus_.write(mag::ADDR, mag::CTRL_REG3_M, mag::MODE_POWER_DOWN);
  } catch (...) {
    Exception::print();
  }
}

//-------------------------------------------------------------------------------------------------
auto InertialSensor::read() -> std::expected<ImuSample, Error> {
  using namespace lsm9ds1;
  using Counts = Vec3<std::int16_t>;
  static constexpr auto MAG_READ_DIVISOR = 6U;

  auto sample = last_sample_;
  sample.timestamp = std::chrono::steady_clock::now();

  const auto gyro_accel = bus_.read<std::array<Counts, 2>>(ag::ADDR, ag::OUT_G);
  if (not gyro_accel) {
    return std::unexpected(gyro_accel.error());
  }
  sample.gyro = gyro_accel->at(0);
  sample.accel = gyro_accel->at(1);

  if ((tick_ % MAG_READ_DIVISOR) == 0) {
    const auto mag = bus_.read<Counts>(mag::ADDR, mag::OUT_M);
    if (not mag) {
      return std::unexpected(mag.error());
    }
    sample.mag = *mag;
  }
  ++tick_;

  sample.inertial_updated = sample.gyro != last_sample_.gyro or sample.accel != last_sample_.accel;
  sample.mag_updated = sample.mag != last_sample_.mag;
  last_sample_ = sample;
  return sample;
}

}  // namespace grape::rpi::sense_hat
