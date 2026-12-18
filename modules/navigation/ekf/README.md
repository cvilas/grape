# EKF

An inertial navigation filter for an IMU aided by GNSS (position, velocity and dual-antenna
heading), a barometer and a magnetometer. It is an error-state extended Kalman filter on the
design of PX4's EKF2, written to be learnt from and built on.

- [Primer on inertial navigation and the error-state Kalman filter](./docs/ekf_primer.md)
- [Design, and mapping to PX4 EKF2](./docs/design.md)
- [Tuning](./docs/tuning.md)

## Features

- 21-state error-state filter: attitude, velocity, position, gyro and accelerometer biases, Earth
  magnetic field and magnetometer offset
- Navigation on the WGS-84 ellipsoid: geodetic position, normal gravity, Earth rate, transport rate,
  Coriolis
- Delayed fusion horizon, so that each measurement is fused at its own time, with an output
  propagated to the present
- Sequential, gated, order-invariant Joseph-form updates, with partial ('consider') updates
- Sensor lever arms, any dual-antenna baseline, barometer and GNSS height references, three
  magnetometer modes
- No hardware dependencies: drivers fill in plain sample structures in SI units
- No allocation after construction; double precision throughout
- A sensor simulator, and tests that check every Jacobian numerically and the estimator's
  consistency on simulated flights

## Usage

```cpp
#include "grape/ekf/estimator.h"

using namespace grape::ekf;
using grape::linalg::Displacement;

auto config = Config{};
config.gnss.antenna = Displacement<Body, Body, PrimaryAntenna>{ Vec3{ 0.1, 0., -0.2 } };  // m
config.gnss_heading.enabled = true;
config.gnss_heading.baseline = Displacement<Body, PrimaryAntenna, SecondaryAntenna>{ Vec3{ 0., 1., 0. } };
config.mag.declination = 0.02;  // rad, east of true north

auto estimator = Estimator::create(config);  // validates the configuration
if (!estimator) { /* estimator.error().message() */ }

// From the drivers, as samples arrive:
estimator->push(imu_sample);   // drives the filter
estimator->push(gnss_sample);  // and GnssHeadingSample, BaroSample, MagSample

if (const auto est = estimator->estimate()) {
  // est->attitude, est->velocity, est->position, and their 1σ uncertainties
}
```

The example runs the estimator on a simulated flight and prints its errors against truth:

```bash
grape_ekf_example
```

```text
 t (s)  roll/pitch (deg)   heading (deg)       vel (m/s)   horiz pos (m)         alt (m)
               error  1σ       error  1σ       error  1σ       error  1σ       error  1σ
  60.0    0.087   0.472   -0.100  0.201    0.037  0.114    0.081  0.163    0.062  0.113
```

## Using it on a Raspberry Pi 5

See [design.md](./docs/design.md#running-on-a-raspberry-pi-5): one driver per sensor converting
readings to sample structures, one estimator thread, and `CLOCK_MONOTONIC` time stamps.
[Connecting drivers](./docs/design.md#connecting-drivers-implementation-hints) explains how to feed
the estimator through GRAPE's `MPSCQueue` (driver threads) or `spmcq` rings (driver processes).
