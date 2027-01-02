# Tuning

The defaults in [`config.h`](../include/grape/ekf/config.h) follow PX4 EKF2, which is tuned for
small multirotors with consumer sensors. This page explains what each group of settings does, and
how to set them for your own hardware.

Settings live in a Lua script: start from [`config/ekf.lua`](../config/ekf.lua), which names the
equivalent PX4 parameter for each value. The script can do the unit conversions for you, such as
turning PX4's per-sample IMU noise into the densities the estimator takes (`density(0.015)`), so
you can enter datasheet or PX4 values as they are. To try a change on the simulated flight, run
`grape_ekf_example --config=my_ekf.lua`.

## The principle

A Kalman filter is tuned when its errors match its covariance: errors mostly within 1σ, nearly
always within 3σ. Two symptoms tell you which way it is off:

- **Overconfident** (σ too small): measurements are rejected by the innovation gates, test ratios
  sit near 1, and the filter resets sensors. Increase process noise, or measurement noise.
- **Underconfident** (σ too large): estimates are noisy, because the filter follows each
  measurement too closely. Decrease process noise.

Watch `Status`: the fused and rejected counts and the test ratio of each aid source. The test ratio
is `y² / (γ² S)`, so for a consistent filter it averages `1/γ²`: 0.04 for a gate of 5. Test ratios
persistently near 1 mean the filter is overconfident, or the sensor is faulty.

## Process noise

`ProcessNoise` holds spectral densities: a variance grows by `density² × dt` over `dt`.

Setting | Meaning | From a datasheet
--------|---------|-----------------
`gyro_noise` | Angle random walk (rad/s/√Hz) | Rate noise density, °/s/√Hz × π/180
`accel_noise` | Velocity random walk (m/s²/√Hz) | Noise density, µg/√Hz × 9.81e-6
`gyro_bias_drift` | Gyro bias random walk (rad/s/√s) | Rarely given; start at 1e-4
`accel_bias_drift` | Accelerometer bias random walk (m/s²/√s) | Rarely given; start at 3e-4
`mag_field_drift`, `mag_bias_drift` | How fast the field and offset may change (T/√s) | Increase if the vehicle travels far or its payload changes

Datasheet noise is for a still sensor on a bench. On a vehicle, vibration, aliasing and unmodelled
errors (scale factor, misalignment) add to it. PX4's defaults (`gyro_noise` 1.5e-3, `accel_noise`
3.5e-2) are 30 to 50 times the datasheet densities of a modern MEMS IMU such as the ICM-42688-P
(2.8 mdps/√Hz, 70 µg/√Hz); start there and reduce them while the filter stays consistent.

PX4 specifies `EKF2_GYR_NOISE` and `EKF2_ACC_NOISE` as per-sample standard deviations at the
filter rate. To convert: density = value × √(filter period). At 100 Hz, PX4's 0.015 rad/s is
1.5e-3 rad/s/√Hz.

## Measurement noise

Each GNSS sample carries its own accuracy estimate, which the filter uses, floored at
`min_position_std` and `min_velocity_std`. Receivers are often optimistic, and their errors are
correlated over seconds to minutes, which the filter treats as white noise. The floors guard
against both. With RTK, lower the floors to a few centimetres.

`baro.noise` is the barometer's short-term noise including propeller wash (PX4 uses 3.5 m for
multirotors; 1 m suits a well-shielded sensor). `mag.noise` covers sensor noise and the residual
calibration error, typically 2 to 10 µT.

## Gates

Gates are in standard deviations of the innovation. Wider gates accept more outliers; narrower
gates reject more good measurements when the filter is overconfident. The defaults (5 for GNSS and
barometer, 3 for the magnetometer and GNSS heading) work for most vehicles.

## Delays

Set each sensor's `delay` to its latency: the time between when the measurement was valid and its
time stamp. For GNSS this is typically 50 to 150 ms; measure it by comparing GNSS velocity with
integrated acceleration during a sharp manoeuvre. `max_delay` must exceed every delay;
for `ekf_node`, by more than the 50 ms it may take to find a restarted driver.

A delay error of `τ` gives a position error of about `speed × τ`, and inflates GNSS test ratios
during accelerations: a sign to check the delay.

## Geometry

Measure, in the body frame (forward-right-down, origin at the IMU):

- `gnss.antenna`: the primary antenna position. Errors here appear as position errors that rotate
  with the vehicle.
- `gnss_heading.baseline`: the vector from the primary to the secondary antenna. A baseline
  azimuth error appears directly as a heading error. Longer baselines give better heading: the
  accuracy is roughly the receiver's relative position accuracy divided by the baseline length.

## Initial uncertainty

`AlignmentConfig` sets the initial standard deviations. Too small, and the filter cannot correct
the initial errors; too large, and the first updates are large and less linear. The defaults suit a
calibrated IMU on a vehicle that is level to within a few degrees.
