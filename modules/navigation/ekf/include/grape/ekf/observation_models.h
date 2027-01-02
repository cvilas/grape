//=================================================================================================
// Copyright (C) 2026 GRAPE Contributors
//=================================================================================================

#pragma once

#include <array>
#include <optional>

#include "grape/ekf/kalman_update.h"
#include "grape/ekf/state.h"

namespace grape::ekf {

//=================================================================================================
// Observation models. See docs/ekf_primer.md, section 7.
//
// Each function predicts a measurement from the nominal state, and returns the innovation
// (measured minus predicted), the Jacobian with respect to the error state, and the noise
// variance. They are pure functions of their arguments: no sensor hardware, no filter logic.
// Adding a sensor means adding one of these, plus the logic that decides when to fuse it.
//=================================================================================================

/// Horizontal position (north, east) of a point at lever arm `point_b` from the IMU
[[nodiscard]] auto horizontalPosition(const NominalState& state, const Geodetic& measured,
                                      const Vec3& point_b, double variance)
    -> std::array<ScalarObservation, 2>;

/// GNSS velocity (north, east, down) of an antenna. The antenna moves faster than the IMU when the
/// vehicle rotates: v_antenna = v + C_nb (ω x r).
/// @param angular_rate_b Body angular rate, bias corrected (rad/s)
[[nodiscard]] auto gnssVelocity(const NominalState& state, const Vec3& measured_ned,
                                const Vec3& antenna_b, const Vec3& angular_rate_b, double variance)
    -> std::array<ScalarObservation, 3>;

/// Altitude of a point at lever arm `point_b` from the IMU (zero for a barometer near the IMU)
[[nodiscard]] auto altitude(const NominalState& state, double measured, const Vec3& point_b,
                            double variance) -> ScalarObservation;

/// Azimuth of a body-fixed baseline, as measured by a dual-antenna GNSS receiver.
/// @return std::nullopt if the baseline is nearly vertical, where its azimuth is undefined
[[nodiscard]] auto gnssHeading(const NominalState& state, double measured, const Vec3& baseline_b,
                               double variance) -> std::optional<ScalarObservation>;

/// Three-axis magnetometer: the Earth field seen from the body plus the hard-iron offset
[[nodiscard]] auto magneticField(const NominalState& state, const Vec3& measured_b, double variance)
    -> std::array<ScalarObservation, 3>;

/// Magnetometer as a compass: the heading at which the measured field, less the hard-iron offset,
/// points to magnetic north. Its Jacobian has heading only: the field is levelled with the
/// estimated tilt, and the errors of tilt and offset count as noise.
/// @param noise Of the measured field, 1σ per axis (T). Heading is less certain where the
/// horizontal field is weak.
/// @return std::nullopt if the horizontal field is nearly zero (near the magnetic poles)
[[nodiscard]] auto magneticHeading(const NominalState& state, const Vec3& measured_b,
                                   double declination, double noise)
    -> std::optional<ScalarObservation>;

/// Declination of the Earth field state: a pseudo-measurement that stops field and heading from
/// rotating together when nothing else observes heading
/// @return std::nullopt if the horizontal field is nearly zero (near the magnetic poles)
[[nodiscard]] auto magneticDeclination(const NominalState& state, double declination,
                                       double variance) -> std::optional<ScalarObservation>;

}  // namespace grape::ekf
