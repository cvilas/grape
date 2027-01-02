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
- Sequential, gated Joseph-form updates, order-invariant unless masked, with partial ('consider')
  updates
- Sensor lever arms, any dual-antenna baseline, barometer and GNSS height references, three
  magnetometer modes
- No hardware dependencies: drivers fill in plain sample structures in SI units
- No allocation after construction; double precision throughout
- A sensor simulator, and tests that check every Jacobian numerically and the estimator's
  consistency on simulated flights

## Usage

The configuration is a Lua script read with the [script](../../common/script/README.md) module.
[`config/ekf.lua`](./config/ekf.lua) sets every value, with units and the equivalent PX4 parameters:
copy it for your vehicle.

```cpp
#include "grape/ekf/estimator.h"
#include "grape/script/script.h"

using namespace grape::ekf;

const auto script = grape::script::ConfigScript::fromFile("my_vehicle.lua");
const auto config = Config::fromConfig(script.table());  // complete and valid, or throws

auto estimator = Estimator::create(config);
if (!estimator) { /* estimator.error().message() */ }

// From the drivers, as samples arrive:
estimator->push(imu_sample);   // drives the filter
estimator->push(gnss_sample);  // and GnssHeadingSample, BaroSample, MagSample

if (const auto est = estimator->estimate()) {
  // est->attitude, est->velocity, est->position, and their 1σ uncertainties
}
```

The example runs the estimator on a simulated flight and prints its errors against truth. It reads
`ekf/ekf.lua` from the standard locations (see `grape::utils::getSearchPaths()`), or the file given
with `--config`: edit a copy to see the effect of a tuning change without rebuilding.

```bash
grape_ekf_example [--config=my_ekf.lua]
```

```text
 t (s)  roll/pitch (deg)   heading (deg)       vel (m/s)   horiz pos (m)         alt (m)
               error  1σ       error  1σ       error  1σ       error  1σ       error  1σ
  60.0    0.087   0.472   -0.100  0.201    0.037  0.114    0.081  0.163    0.062  0.113
```

## Running it as a process

`grape_ekf_node` runs the estimator on samples that sensor drivers write into shared-memory rings,
one per sensor ([`rings.h`](../nav_interface/include/grape/nav_interface/rings.h)), and writes each
estimate to the `nav_estimate` ring for any process to read. `grape_ekf_sim` stands in for the
drivers with the simulated flight. Start the node first: it waits for the rings, and must see the
vehicle still to align.

```bash
grape_ekf_node [--config=my_ekf.lua]   # terminal 1
grape_ekf_sim                          # terminal 2
```

A driver for real hardware fills the sample structures and writes them with
`rings::createWriter<ImuSample>()` and `rings::write()`, as the
[Sense HAT driver](../../rpi/rpi_sense_hat/docs/ekf.md) does. See
[Connecting drivers](./docs/design.md#connecting-drivers) and, for the Raspberry Pi 5,
[design.md](./docs/design.md#running-on-a-raspberry-pi-5).

## Known limitations

- GNSS fusion is tested in simulation only
- Without GNSS, heading relies on the magnetometer: it is only as good as its calibration, and the
  estimated uncertainty is too small when the field is disturbed
