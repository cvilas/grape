//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/ekf/geodesy.h"

#include <cmath>

namespace grape::ekf {

//-------------------------------------------------------------------------------------------------
auto radiiOfCurvature(double latitude) -> Radii {
  using namespace wgs84;
  const auto sin_lat = std::sin(latitude);
  const auto den = 1. - (ECCENTRICITY_SQUARED * sin_lat * sin_lat);
  const auto sqrt_den = std::sqrt(den);
  return {
    .meridian = SEMI_MAJOR_AXIS * (1. - ECCENTRICITY_SQUARED) / (den * sqrt_den),
    .transverse = SEMI_MAJOR_AXIS / sqrt_den,
  };
}

//-------------------------------------------------------------------------------------------------
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
auto normalGravity(double latitude, double altitude) -> double {
  using namespace wgs84;
  const auto sin2 = std::sin(latitude) * std::sin(latitude);
  const auto surface = EQUATORIAL_GRAVITY * (1. + (SOMIGLIANA_CONSTANT * sin2)) /
                       std::sqrt(1. - (ECCENTRICITY_SQUARED * sin2));
  return surface - (FREE_AIR_GRADIENT * altitude);
}

//-------------------------------------------------------------------------------------------------
auto earthRate(double latitude) -> Vec3 {
  using wgs84::EARTH_ROTATION_RATE;
  return Vec3{ EARTH_ROTATION_RATE * std::cos(latitude), 0.,
               -EARTH_ROTATION_RATE * std::sin(latitude) };
}

//-------------------------------------------------------------------------------------------------
auto transportRate(const Geodetic& position, const Vec3& velocity_ned) -> Vec3 {
  const auto radii = radiiOfCurvature(position.latitude);
  const auto r_n = radii.meridian + position.altitude;
  const auto r_e = radii.transverse + position.altitude;
  return Vec3{ velocity_ned(1) / r_e,   //
               -velocity_ned(0) / r_n,  //
               -velocity_ned(1) * std::tan(position.latitude) / r_e };
}

//-------------------------------------------------------------------------------------------------
auto displace(const Geodetic& position, const Vec3& displacement_ned) -> Geodetic {
  const auto radii = radiiOfCurvature(position.latitude);
  const auto r_n = radii.meridian + position.altitude;
  const auto r_e = radii.transverse + position.altitude;
  return {
    .latitude = position.latitude + (displacement_ned(0) / r_n),
    .longitude =
        wrapPi(position.longitude + (displacement_ned(1) / (r_e * std::cos(position.latitude)))),
    .altitude = position.altitude - displacement_ned(2),
  };
}

//-------------------------------------------------------------------------------------------------
auto displacementNed(const Geodetic& from, const Geodetic& to) -> Vec3 {
  const auto radii = radiiOfCurvature(from.latitude);
  const auto r_n = radii.meridian + from.altitude;
  const auto r_e = radii.transverse + from.altitude;
  return Vec3{ (to.latitude - from.latitude) * r_n,
               wrapPi(to.longitude - from.longitude) * r_e * std::cos(from.latitude),
               -(to.altitude - from.altitude) };
}

//-------------------------------------------------------------------------------------------------
auto pressureAltitude(double static_pressure) -> double {
  // ISA troposphere: h = T0/L (1 - (p/p0)^(R L / g0))
  static constexpr auto SEA_LEVEL_PRESSURE = 101325.;    // Pa
  static constexpr auto SEA_LEVEL_TEMPERATURE = 288.15;  // K
  static constexpr auto LAPSE_RATE = 0.0065;             // K/m
  static constexpr auto EXPONENT = 0.190263;             // R L / g0
  return (SEA_LEVEL_TEMPERATURE / LAPSE_RATE) *
         (1. - std::pow(static_pressure / SEA_LEVEL_PRESSURE, EXPONENT));
}

}  // namespace grape::ekf
