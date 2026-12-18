//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include "grape/ekf/so3.h"
#include "grape/ekf/types.h"

namespace grape::ekf {

//=================================================================================================
// WGS-84 Earth model for navigation on a rotating, ellipsoidal Earth. See docs/ekf_primer.md,
// section 4. Sources: NIMA TR8350.2 (constants, normal gravity); Groves, "Principles of GNSS,
// Inertial, and Multisensor Integrated Navigation Systems", 2nd ed., ch. 2 and 5.
//
// Latitude and longitude are singular at the poles (east displacements divide by cos(latitude)).
// The functions here are valid for |latitude| < 89°.
//=================================================================================================

namespace wgs84 {
inline constexpr auto SEMI_MAJOR_AXIS = 6378137.0;              //!< a (m)
inline constexpr auto ECCENTRICITY_SQUARED = 6.69437999014e-3;  //!< e²
inline constexpr auto EARTH_ROTATION_RATE = 7.292115e-5;        //!< Ω (rad/s)
inline constexpr auto EQUATORIAL_GRAVITY = 9.7803253359;        //!< γ_e (m/s²)
inline constexpr auto SOMIGLIANA_CONSTANT = 1.931852652458e-3;  //!< k in Somigliana's formula
inline constexpr auto FREE_AIR_GRADIENT = 3.086e-6;             //!< dγ/dh near the surface (1/s²)
}  // namespace wgs84

//=================================================================================================
/// Principal radii of curvature of the ellipsoid
struct Radii {
  double meridian{ 0. };    //!< R_N: north-south curvature (m)
  double transverse{ 0. };  //!< R_E: east-west curvature (m)
};

/// @return Radii of curvature at a latitude (rad)
[[nodiscard]] auto radiiOfCurvature(double latitude) -> Radii;

/// @return Magnitude of normal gravity (m/s²) at a latitude (rad) and ellipsoidal height (m):
/// Somigliana's formula with a free-air correction for height
[[nodiscard]] auto normalGravity(double latitude, double altitude) -> double;

/// @return Earth's rotation rate relative to inertial space, resolved in NED (rad/s): ω_ie
[[nodiscard]] auto earthRate(double latitude) -> Vec3;

/// @return Transport rate: rotation rate of the NED frame relative to the Earth caused by moving
/// over the curved surface, resolved in NED (rad/s): ω_en
/// @param position Current position
/// @param velocity_ned Ground velocity in NED (m/s)
[[nodiscard]] auto transportRate(const Geodetic& position, const Vec3& velocity_ned) -> Vec3;

/// @return Position displaced from `position` by a small NED displacement (m). First order in the
/// displacement: accurate to millimetres for displacements of a few hundred metres.
[[nodiscard]] auto displace(const Geodetic& position, const Vec3& displacement_ned) -> Geodetic;

/// @return NED displacement (m) from `from` to `to`; the inverse of displace() to first order
[[nodiscard]] auto displacementNed(const Geodetic& from, const Geodetic& to) -> Vec3;

/// @return Pressure altitude (m) of a static pressure (Pa) in the ISA standard atmosphere
/// (troposphere). Valid from about -500 m to 11 km.
[[nodiscard]] auto pressureAltitude(double static_pressure) -> double;

}  // namespace grape::ekf
