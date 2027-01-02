# Design

## Scope

An inertial navigation filter for a vehicle with an IMU, GNSS (position, velocity and dual-antenna
heading), a barometer and a magnetometer, following the design of PX4 EKF2 (v1.15 to v1.18). It is
written to be read: [the primer](./ekf_primer.md) explains the theory, and each part of the code
maps to one idea. It is also written to be used, as the core of a state estimator on a Raspberry Pi
5.

Goals, in order:

1. **Correct and consistent.** Errors match the reported covariance. Every Jacobian is tested
   against numerical derivatives; the estimator is tested against a simulated flight.
2. **Decoupled from hardware.** The estimator consumes plain data structures in SI units. Drivers,
   threads and I/O live outside the module.
3. **Readable.** One concept per file, pure functions where possible, and comments that say why.
4. **Fast enough without tricks.** Double precision and dense matrices. No code generation.

## Source layout

File | Responsibility | Depends on
-----|----------------|-----------
[`types.h`](../../nav_interface/include/grape/nav_interface/types.h) | Frames, sample structures, time | linalg
[`so3.h`](../../nav_interface/include/grape/nav_interface/so3.h) | Exp, Log, skew, Euler angles | linalg
[`geodesy.h`](../include/grape/ekf/geodesy.h) | WGS-84: radii, gravity, Earth and transport rate, displacements | so3
[`state.h`](../include/grape/ekf/state.h) | Nominal state, error-state layout, `inject` (⊞) and `difference` (⊟) | geodesy
[`propagation.h`](../include/grape/ekf/propagation.h) | Strapdown equations, F, Q, covariance prediction | state
[`kalman_update.h`](../include/grape/ekf/kalman_update.h) | Sequential gated Joseph update with masks | state
[`observation_models.h`](../include/grape/ekf/observation_models.h) | h(x), H and R for each sensor | state
[`imu_down_sampler.h`](../include/grape/ekf/imu_down_sampler.h) | IMU rate to filter rate | so3
[`time_buffer.h`](../include/grape/ekf/time_buffer.h) | Fixed-capacity time-ordered ring buffer | types
[`height_bias_estimator.h`](../include/grape/ekf/height_bias_estimator.h) | Offset of a height source | types
[`config.h`](../include/grape/ekf/config.h) | Configuration, defaults, validation, reading from a script | script
[`estimator.h`](../include/grape/ekf/estimator.h) | Timing, alignment, sensor logic, resets: the public entry point | all above
[`simulation.h`](../include/grape/ekf/simulation.h) | Simulated flight and sensors, for tests and learning | geodesy
[`rings.h`](../../nav_interface/include/grape/nav_interface/rings.h) | Shared-memory rings between drivers, estimator and consumers | realtime

`types.h`, `so3.h` and `rings.h` are in the [nav_interface](../../nav_interface/README.md) module,
shared with drivers. The lower layers are pure functions of their arguments. `Estimator` is the only
stateful class with logic, and the only one most users need.

## Interface

```cpp
const auto config = grape::ekf::Config::fromConfig(script.table());  // throws if incomplete
auto estimator = grape::ekf::Estimator::create(config);  // std::expected<Estimator, Error>
estimator->push(imu_sample);      // drives the filter
estimator->push(gnss_sample);     // buffered until the fusion horizon reaches it
estimator->push(heading_sample);
estimator->push(baro_sample);
estimator->push(mag_sample);
if (const auto est = estimator->estimate()) { /* attitude, velocity, position, 1σ */ }
const auto& status = estimator->status();  // per-sensor fused/rejected/reset counters
```

- **Samples are data, not devices.** `ImuSample`, `GnssSample`, `GnssHeadingSample`, `BaroSample`
  and `MagSample` ([`types.h`](../../nav_interface/include/grape/nav_interface/types.h)) hold SI
  quantities in the IMU's body frame. A driver for any chip fills one in. They live in the
  [nav_interface](../../nav_interface/README.md) module, so that a driver does not depend on the
  estimator.
- **Time stamps** are `std::chrono::steady_clock` time points (CLOCK_MONOTONIC on Linux): the
  instant the sample was valid, as far as the driver knows. Each sensor's `delay` in `Config` is
  subtracted to account for latency the driver cannot see.
- **Estimates carry UTC too.** The estimator runs on the monotonic clock only: a wall clock steps when
  it is set, such as by NTP after a Raspberry Pi boots. `ekf_node` adds `Estimate::utc_time` when it
  publishes.
- **Configuration is built whole.** As elsewhere in GRAPE, each configuration structure has a
  `fromConfig()` factory that reads it from a [script](../../../common/script/README.md) table in
  one expression, so the result can be `const`. Every key is required (only `mag.declination` is
  optional), so a script cannot silently fall back to a default; errors name the table and key.
  Enumerations are written by name (`fusion = "HeadingOnly"`), displacements as three coordinates
  (`antenna = { 0.1, 0, -0.2 }`). [`config/ekf.lua`](../config/ekf.lua) is complete and
  commented; Lua expressions let it state unit conversions (`delay = 110 * ms`) and derived values
  (declination from the field components) instead of precomputed numbers. A test checks that it
  matches the simulator and the C++ defaults.
- **Configuration is validated**, by `Config::fromConfig()` and again by `Estimator::create()`,
  which returns an error instead of an estimator that would misbehave. A configuration built in
  C++, as the tests do, skips the script but not the validation. Lever arms and the dual-antenna
  baseline are typed displacements (`Displacement<Body, Body, PrimaryAntenna>`), so they cannot be
  swapped.
- **No allocation after construction**, and no exceptions on the update path: suitable for a
  real-time thread.
- **Not thread safe.** Feed one estimator from one thread.

## Data flow and timing

```mermaid
flowchart LR
  subgraph drivers [Drivers: outside the module]
    IMU; GNSS; BARO[Barometer]; MAG[Magnetometer]
  end
  IMU -->|ImuSample| DS[ImuDownSampler]
  DS -->|100 Hz| IB[(IMU buffer)]
  GNSS -->|GnssSample, GnssHeadingSample| AB[(aid buffers)]
  BARO -->|BaroSample| AB
  MAG -->|MagSample| AB
  IB -->|oldest sample| STEP
  subgraph STEP [step at the fusion horizon]
    P[predictState, predictCovariance] --> C[controlGnss, controlGnssHeading, controlBaro, controlMag]
  end
  AB -->|samples up to the horizon| C
  STEP -->|state, P| OUT[updateOutput: re-propagate buffered IMU]
  IB --> OUT
  OUT --> EST[Estimate at the newest IMU time]
```

```text
time ─────────────────────────────────────────────────────────────►
                     fusion horizon                            now
                          │◄────────── max_delay (0.2 s) ─────────►│
IMU buffer                ● ● ● ● ● ● ● ● ● ● ● ● ● ● ● ● ● ● ● ●
GNSS (epoch = stamp - delay)  ▲ fused when the horizon reaches it
state_, covariance_ ──────┘
output_ = state_ propagated through the IMU buffer ─────────────────►┘
```

Every filter period, the oldest buffered IMU sample is popped and the filter steps to its time: one
prediction, then every aiding sample with an epoch at or before that time. Within a step, sources
are fused in a fixed order: GNSS, dual-antenna heading, barometer, magnetometer, position hold.

## Mapping to PX4 EKF2

Concept | PX4 EKF2 | Here
--------|----------|-----
Formulation | Error-state EKF, left attitude error (v1.15) | Same
Error states | 24: attitude, velocity, position, gyro bias, accel bias, Earth field, mag offset, wind (2), terrain | 21: the same without wind and terrain
Position | Latitude, longitude, altitude (v1.16) | Same
Gravity | Latitude-dependent normal gravity (v1.18) | Same, plus a free-air gradient
Earth rate, transport rate, Coriolis | Modelled | Modelled, including the transport rate in the attitude prediction
Precision | `float` (microcontrollers) | `double`
Covariance prediction | SymForce-generated sparse code | Dense `F P Fᵀ + Q` with analytic `F`
Measurement update | Sequential scalar, Joseph form, gated at the prior, order-invariant unless masked (2026) | Same
Jacobians | SymForce, from a symbolic derivation | Hand-derived, checked against finite differences in tests
Delayed fusion horizon | IMU and aid ring buffers, `EKF2_DELAY_MAX` | Same (`TimeBuffer`, `Config::max_delay`)
Output predictor | Complementary filter at IMU rate | Exact re-propagation of the buffered IMU samples
IMU down-sampling | Coning-corrected accumulation to `EKF2_PREDICT_US` | Rotation-composing accumulation: exact between raw samples; within them, left to the driver (primer, section 5.1)
Height | Reference source (`EKF2_HGT_REF`) plus offset estimators for the others | Same, for barometer and GNSS
Magnetometer | 3-axis fusion, heading-only mode, declination fusion, field from WMM tables | Same, with declination from `Config`. Heading-only works as a compass: it corrects heading only, and does not estimate the offset
Dual-antenna heading | `EKF2_GPS_CTRL` yaw bit, `EKF2_GPS_YAW_OFF` | Any baseline vector in body, from `Config`
Innovation sign | `innov = h(x) - z` | `y = z - h(x)` (textbook). `δx = K y` either way, with the matching sign of K
Quaternion | Hamilton | JPL, from `grape::linalg` (`rotationMatrix(q) = C_nb`)

## What is left out, and how to add it

The goal was the subset of EKF2 that the target sensors can use. In rough order of usefulness:

Feature | Why it is omitted | To add it
--------|-------------------|----------
Zero-velocity updates when landed | Needs a landed detector, which is vehicle specific | Fuse `v = 0` with a small variance when the caller says the vehicle is still: one more observation model
Wind (2 states) | Not observable without airspeed or a drag model | Add a `WIND` block, a random-walk Q, and an airspeed or drag observation model
Terrain height (1 state) | Needs a range finder or optical flow | Add a `TERRAIN` block and a range-finder model `h = (altitude - terrain) / cos(tilt)`
Optical flow, range finder, external vision | No such sensors here | One observation model and one `control...()` function each
Magnetic field model | Declination comes from `Config` | Look up declination, inclination and strength from the WMM at the first GNSS fix
GNSS heading fused into velocity heading resets | Simpler logic here | See PX4 `gps_yaw_fusion.cpp`
Multiple instances, IMU selection | One IMU | Run several `Estimator` objects and select on their test ratios
Bad-accelerometer and clipping detection | Hardware specific | Inflate `accel_noise` for samples flagged by the driver

Adding a state means: a new `StateBlock` and a larger `state::SIZE`, its line in `inject()` and
`difference()`, its blocks of `F` and `Q`, and its initial variance. The finite-difference tests
then check the new Jacobian blocks automatically.

## Numerical choices

- **Double precision throughout.** A Raspberry Pi 5 does double precision at full speed, and it
  removes a class of problems: in `float`, a geodetic latitude resolves only ~0.4 m.
- **Explicit symmetrisation** after every prediction and update, and the **Joseph form**: `P` stays
  symmetric and positive definite without ad hoc fixes.
- **Commit on success.** An update works on a copy of `P` and commits only if every component
  succeeded and the result is finite.
- **Finite inputs only.** `push()` drops a sample with any value that is not finite. A NaN reaching
  a reset, which no gate guards, would spread through the whole state.
- **Resets carry `P` with them.** Correcting the attitude, or turning the heading, changes what the
  attitude error is measured from. `P` is transformed to match (primer, section 3.3). A state reset
  to a sensor keeps the uncertainty of what links them, such as a lever arm (primer, section 8.4).
- **Alignment measures the gyro bias**: the vehicle is still, so the average rate is the bias. Heading
  would otherwise drift until the filter learns it.
- **Clamped biases.** Bias estimates are clamped to `Config::imu` limits after every update, as in
  PX4.

## Running on a Raspberry Pi 5

The estimator is a library. A typical application on the Pi has:

- **One driver per sensor**, each converting raw readings to the sample structures. For example: an
  SPI IMU read on its data-ready interrupt, at 1 kHz or more so that `ImuSample::fromRates()`
  leaves little coning uncorrected (rates rotated into the vehicle body frame); a dual-antenna receiver pair (such as two u-blox F9P in moving-base
  configuration, where `UBX-NAV-PVT` gives `GnssSample` and `UBX-NAV-RELPOSNED` gives the baseline
  heading and its accuracy for `GnssHeadingSample`); an I²C barometer (pressure to altitude with
  `pressureAltitude()`); and a calibrated magnetometer.
- **One estimator thread** that owns the `Estimator` and takes samples from the drivers through a
  queue, in the order they arrive (see [Connecting drivers](#connecting-drivers)).
  Real-time priority (`SCHED_FIFO`) for this thread and the IMU driver avoids scheduling jitter.
- **Time stamps from `CLOCK_MONOTONIC`** taken as close to the measurement as possible: in the
  interrupt handler for the IMU, at the GNSS time pulse if available. Set each `delay` in `Config`
  to the remaining latency.

Calibrate before flight: magnetometer soft iron and scale (the filter estimates only the hard-iron
offset), accelerometer scale and misalignment, and the sensor-to-body rotations. Measure the lever
arm and the antenna baseline in the body frame.

Cost: the example simulates and estimates a 120 s flight (12,000 filter steps, 48,000 IMU samples)
in 0.14 s on an AMD Ryzen AI Max+ 395, about 12 µs per filter step including the simulator and an
output at every IMU sample. A
Cortex-A76 is a few times slower: expect well under 1% of one core at 100 Hz. Memory is fixed at
construction: about 25 kB, mostly sample buffers.

## Connecting drivers

The estimator stops at `push()` on purpose: it is single-threaded, and knows nothing of threads,
processes or devices. The glue lives in
[`rings.h`](../../nav_interface/include/grape/nav_interface/rings.h) and the
[`ekf_node`](../apps/node/ekf_node.cpp) app, built on GRAPE's
[realtime](../../../common/realtime/README.md) building blocks.

```mermaid
flowchart LR
  imu[IMU driver] -- nav_imu --> node
  gnss[GNSS driver] -- nav_gnss, nav_gnss_heading --> node
  baro[Barometer driver] -- nav_baro --> node
  mag[Magnetometer driver] -- nav_mag --> node
  node[ekf_node] -- nav_estimate --> users[Controllers, loggers]
  node -- nav_estimate --> hud[nav_display]
  node -- nav_estimate --> link[nav_link] -- network --> remote[Other hosts]
```

[nav_display](../../nav_display/README.md) shows the estimates, and
[nav_link](../../nav_link/README.md) writes them to the same ring on other hosts.

**One `grape::spmcq` ring per frame type.** Each driver process creates and owns the ring for its
sample type (`rings::createWriter<ImuSample>()`) and writes samples into it; it never blocks, and a
slow reader never stalls it. Any number of processes read a ring, each at its own pace. `rings.h`
fixes each ring's name and capacity (over a second of data), and tags it with the frame format,
so that a reader built against different structures is refused. Frames are the structures' bytes,
so frame types must be trivially copyable: the `rings::Frame` concept enforces it. Time stamps are
comparable across processes: `steady_clock` is `CLOCK_MONOTONIC`, which is system-wide on Linux.

**The node** waits for the rings of the sensors its configuration enables, then polls them every
2 ms from a [`realtime::Thread`](../../../common/realtime/include/grape/realtime/thread.h),
with real-time priority and locked memory when permitted. Each cycle it drains the aiding rings
first, then the IMU ring, so that aiding samples are buffered before the IMU sample that moves the
fusion horizon past them; then it writes the estimate, if it advanced, to `nav_estimate`. Its main
thread reads that ring like any other consumer, and prints a status line every second.

**Drivers may restart.** Each run of a driver has its own ring. The real-time thread reads the old
one to its end (`Status::Retired`), then hands its reader to the main thread, which connects to the
new ring and hands it back. An atomic flag says whose turn it is, so neither thread waits. The node
reads the new ring from its first frame, and looks for it every 50 ms. Aiding samples written
meanwhile are in time to fuse if `max_delay` exceeds the sensor's delay by more. The time without an
IMU driver is a gap in IMU data, handled as below. After a crash, the old ring is retired only when
the driver starts again. Every second, the main thread names the drivers that are not running
(`Reader::hasWriter()`).

**IMU data should not be skipped**: the filter integrates every increment. The node reads with
`Policy::Next`, and counts a gap when an IMU sample does not start where the previous one ended (a
lapped reader, or a stalled driver). The motion over a gap is lost, and the covariance does not
know it, so the estimator is briefly overconfident. It carries on regardless, as a mobile robot
cannot stop to re-align mid-mission: the gates reject GNSS until `reset_timeout`, counted from the
last fusion, and the states GNSS observes are then reset to it. After a 4 s gap in a turn, 45° of
heading error and 40 m of position error are gone within a second of the timeout (the test "GNSS
corrects the estimate after a gap in IMU data"). Without GNSS, a magnetometer that was rejected for as
long resets the heading instead. Lost frames on other rings are harmless.

**Limitations.** Recording the rings to a file, and replaying them into an `Estimator` offline,
would give repeatable runs on real data for tuning; it is not written yet.

**Drivers as threads in one process** need no rings: a `grape::realtime::MPSCQueue` of
`std::variant<ImuSample, GnssSample, ...>`, popped by the estimator thread and `std::visit`ed into
`Estimator::push()`, is enough.

**Inside the estimator, `TimeBuffer` stays.** The estimator's buffers need operations the queues do
not offer: remove every sample at or before the fusion horizon (`popUpTo()`), and read the buffered
IMU samples in place to propagate the output (`at()`). One thread uses them, so they need no
synchronisation.

## Relation to the `feat/ahrs` branch

That branch plans a 9-state multiplicative EKF for attitude only. This module covers the same
ground (attitude from gyro, accelerometer and magnetometer) within a full navigation filter. Without
GNSS it runs as an AHRS with altitude: the position hold keeps the horizontal channel bounded while
the accelerometer and magnetometer correct attitude.

## Limitations

- Not for polar regions (|latitude| > 89°): the geodetic position update divides by cos(latitude).
- With a barometer height reference, absolute altitude carries the error of the first GNSS fix
  ([primer](./ekf_primer.md), section 8.5).
- GNSS aiding has been tested in simulation only.
- Heading from a magnetometer is only as good as its calibration. A disturbed field, such as from
  nearby electronics or steel, gives a wrong heading that the covariance does not show.
- Heading is unobservable with no heading sensor and no horizontal acceleration. The covariance
  reports it; the estimate drifts with the gyro bias.
- The simulator's sensors have white noise only. Real GNSS errors are correlated over minutes, so
  real errors will be larger than the simulated ones, and the GNSS noise floors in `Config`
  (`min_position_std`, `min_velocity_std`) matter more.

## References


- PX4-Autopilot, `src/modules/ekf2/EKF/`.
- J. Solà, "Quaternion kinematics for the error-state Kalman filter", arXiv:1711.02508, 2017.
- P. G. Savage, "Strapdown Inertial Navigation Integration Algorithm Design, Part 1: Attitude
  Algorithms", Journal of Guidance, Control, and Dynamics 21(1), 1998.
- P. D. Groves, "Principles of GNSS, Inertial, and Multisensor Integrated Navigation Systems",
  2nd ed., Artech House, 2013.
