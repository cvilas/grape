//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include "device.h"

//=================================================================================================
/// LSM9DS1 registers (from ST DocID025715)
namespace grape::rpi::sense_hat::lsm9ds1 {

/// Accelerometer and gyroscope
namespace ag {
static constexpr auto ADDR = DevAddr{ 0x6A };
static constexpr std::uint8_t ID = 0x68;

static constexpr auto CTRL_REG1_G = RegAddr{ 0x10 };   //!< Gyro ODR, full-scale, bandwidth
static constexpr auto CTRL_REG6_XL = RegAddr{ 0x20 };  //!< Accel ODR, full-scale, bandwidth
static constexpr auto CTRL_REG8 = RegAddr{ 0x22 };

/// Start of gyro data. When both sensors run at the same ODR, reads continue from the end of gyro
/// data (0x1D) to the start of accel data (0x28).
static constexpr auto OUT_G = RegAddr{ 0x18 };

/// CTRL_REG1_G and CTRL_REG6_XL values
static constexpr std::uint8_t POWER_DOWN = 0x00;
static constexpr std::uint8_t GYRO_476HZ_2000DPS = 0xB8;
static constexpr std::uint8_t ACCEL_476HZ_16G = 0xA8;

/// CTRL_REG8: Block data update, auto-increment register address
static constexpr std::uint8_t BDU_ADD_INC = 0x44;
}  // namespace ag

/// Magnetometer
namespace mag {
static constexpr auto ADDR = DevAddr{ 0x1C };
static constexpr std::uint8_t ID = 0x3D;

static constexpr auto CTRL_REG1_M = RegAddr{ 0x20 };
static constexpr auto CTRL_REG2_M = RegAddr{ 0x21 };
static constexpr auto CTRL_REG3_M = RegAddr{ 0x22 };
static constexpr auto CTRL_REG4_M = RegAddr{ 0x23 };
static constexpr auto CTRL_REG5_M = RegAddr{ 0x24 };
static constexpr auto OUT_M = RegAddr{ 0x28U | AUTO_INC };

/// CTRL_REG1_M: Temperature compensation, XY ultra-high performance, 80 Hz
static constexpr std::uint8_t CFG_80HZ_ULTRA = 0xFC;
/// CTRL_REG2_M: Full scale +/-4 gauss
static constexpr std::uint8_t SCALE_4GAUSS = 0x00;
/// CTRL_REG3_M: Operating mode
static constexpr std::uint8_t MODE_CONTINUOUS = 0x00;
static constexpr std::uint8_t MODE_POWER_DOWN = 0x03;
/// CTRL_REG4_M: Z ultra-high performance
static constexpr std::uint8_t Z_ULTRA_HIGH = 0x0C;
/// CTRL_REG5_M: Block data update
static constexpr std::uint8_t BDU = 0x40;
}  // namespace mag

}  // namespace grape::rpi::sense_hat::lsm9ds1
