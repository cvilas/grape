//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <algorithm>
#include <type_traits>

#include "device.h"

//=================================================================================================
/// HTS221 registers and conversions (from ST DocID026333)
namespace grape::rpi::sense_hat::hts221 {

static constexpr auto ADDR = DevAddr{ 0x5F };
static constexpr std::uint8_t ID = 0xBC;

static constexpr auto CTRL_REG1 = RegAddr{ 0x20 };
static constexpr auto DATA_OUT = RegAddr{ 0x28U | AUTO_INC };
static constexpr auto CALIBRATION = RegAddr{ 0x30U | AUTO_INC };

/// CTRL_REG1 values
static constexpr std::uint8_t POWER_DOWN = 0x00;
static constexpr std::uint8_t CFG_12HZ = 0x87;  //!< Power on, block data update, 12.5 Hz

/// Layout of registers from DATA_OUT
struct RawData {
  std::int16_t humidity;
  std::int16_t temperature;
};

/// Layout of registers from CALIBRATION
struct RawCalibration {
  std::uint8_t h0_rh_x2;
  std::uint8_t h1_rh_x2;
  std::uint8_t t0_degc_x8;
  std::uint8_t t1_degc_x8;
  std::uint8_t reserved0;
  std::uint8_t t1_t0_msb;  //!< Bits [3:2] and [1:0] are the upper bits of t1_degc_x8 and t0_degc_x8
  std::int16_t h0_t0_out;
  std::int16_t reserved1;
  std::int16_t h1_t0_out;
  std::int16_t t0_out;
  std::int16_t t1_out;
};
static_assert(std::has_unique_object_representations_v<RawCalibration>, "Must not have padding");

/// Line through two calibration points (ST Technical Note TN1218)
class Line {
public:
  constexpr Line(std::int16_t x0, float y0, std::int16_t x1, float y1)
    : slope_((y1 - y0) / static_cast<float>(x1 - x0))
    , offset_(y0 - (slope_ * static_cast<float>(x0))) {
  }
  [[nodiscard]] constexpr auto operator()(std::int16_t raw) const -> float {
    return offset_ + (slope_ * static_cast<float>(raw));
  }

private:
  float slope_;
  float offset_;
};

/// Converts raw data to physical units
class Calibration {
public:
  // NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers)
  constexpr explicit Calibration(const RawCalibration& raw)
    : humidity_(raw.h0_t0_out, static_cast<float>(raw.h0_rh_x2) / 2.F,  //
                raw.h1_t0_out, static_cast<float>(raw.h1_rh_x2) / 2.F)
    , temperature_(
          raw.t0_out, static_cast<float>(raw.t0_degc_x8 | ((raw.t1_t0_msb & 0x03U) << 8U)) / 8.F,
          raw.t1_out, static_cast<float>(raw.t1_degc_x8 | ((raw.t1_t0_msb & 0x0CU) << 6U)) / 8.F) {
  }

  [[nodiscard]] constexpr auto relativeHumidityPercent(const RawData& raw) const -> float {
    return std::clamp(humidity_(raw.humidity), 0.F, 100.F);
  }
  // NOLINTEND(cppcoreguidelines-avoid-magic-numbers)

  [[nodiscard]] constexpr auto temperatureCelsius(const RawData& raw) const -> float {
    return temperature_(raw.temperature);
  }

private:
  Line humidity_;
  Line temperature_;
};

}  // namespace grape::rpi::sense_hat::hts221
