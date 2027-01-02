//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#include "grape/ekf/geodesy.h"

#include <cmath>

namespace grape::ekf {

namespace {

//-------------------------------------------------------------------------------------------------
/// @return Radii of curvature at the height of a position
auto radiiAt(const Geodetic& position) -> Radii {
  const auto [meridian, transverse] = radiiOfCurvature(position.latitude);
  return { .meridian = meridian + position.altitude, .transverse = transverse + position.altitude };
}

}  // namespace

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
  const auto [r_n, r_e] = radiiAt(position);
  return Vec3{ velocity_ned(1) / r_e,   //
               -velocity_ned(0) / r_n,  //
               -velocity_ned(1) * std::tan(position.latitude) / r_e };
}

//-------------------------------------------------------------------------------------------------
auto displace(const Geodetic& position, const Vec3& displacement_ned) -> Geodetic {
  const auto [r_n, r_e] = radiiAt(position);
  return {
    .latitude = position.latitude + (displacement_ned(0) / r_n),
    .longitude =
        wrapPi(position.longitude + (displacement_ned(1) / (r_e * std::cos(position.latitude)))),
    .altitude = position.altitude - displacement_ned(2),
  };
}

//-------------------------------------------------------------------------------------------------
auto displacementNed(const Geodetic& from, const Geodetic& to) -> Vec3 {
  const auto [r_n, r_e] = radiiAt(from);
  return Vec3{ (to.latitude - from.latitude) * r_n,
               wrapPi(to.longitude - from.longitude) * r_e * std::cos(from.latitude),
               -(to.altitude - from.altitude) };
}

}  // namespace grape::ekf
