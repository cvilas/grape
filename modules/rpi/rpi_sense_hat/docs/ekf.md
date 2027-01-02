# Running the EKF on the Sense HAT

`grape_sense_hat_nav_driver` writes IMU, magnetometer and barometer samples to shared-memory rings.
`grape_ekf_node` reads them and runs the [EKF](../../../navigation/ekf/README.md).

There is no GNSS, so expect attitude, heading and altitude. Horizontal position is held fixed. See
[GNSS options](./gnss_options.md) for receivers that could be added.

## Setup

- Estimates are also stamped in UTC, which is right once the Pi has synchronised its clock: see
  `timedatectl`. The estimator itself is not affected.
- Set the i2c bus to 400 kHz, and on a Pi 4 configure the build with `-DTARGET_ARCH=armv8-a`. See
  the [README](../README.md).
- Your user needs access to `/dev/i2c-1`: `sudo usermod -aG i2c $USER`, then log in again.
- Real-time scheduling is optional, and recommended: see
  [schedule.h](../../../common/realtime/include/grape/realtime/schedule.h).

To build only what is needed:

```bash
cmake --preset native -DBUILD_MODULES="ekf;rpi_sense_hat" -DTARGET_ARCH=armv8-a
cmake --build build/native
```

## Usage

Calibrate the magnetometer once, where the board will be used. Start the driver, turn the board
slowly through all orientations, upside down included, for about 30 s, then press ctrl-c. It prints
the `--mag_offset` to use from then on. Accuracy matters: Earth's horizontal field is only about 20 µT in
the UK, so an error of 5 µT can turn heading by 15°.

```bash
grape_sense_hat_nav_driver
```

Then run both processes, with the board still for the first few seconds:

```bash
grape_ekf_node --config=ekf/sense_hat.lua        # terminal 1
grape_sense_hat_nav_driver --mag_offset=x,y,z    # terminal 2
```

With `--display=true`, the driver also shows the node's estimate on the LED matrix:

- The dot on the outer ring points north. Red: heading known to 10° (1σ) or better. Amber: worse.
- The bubble in the middle moves towards the high side, one pixel per 5°, and is green when level.
- Dark: no estimate, for instance while aligning.

Redrawing delays some IMU reads by a few milliseconds while the board turns, because the LEDs share
the i2c bus. Leave the display off for the best accuracy.

The driver should report about 500 IMU, 83 magnetometer and 25 barometer samples per second. The node
should report no lost samples. Occasional read errors and IMU gaps are a
[known limitation](../README.md#known-limitations).

## Checks

Body axes are forward, right and down, with the LEDs facing up. Forward is the edge with the Pi's USB
ports.

Do this | Expect
--------|-------
Leave it still for a minute | Roll, pitch and heading settle and stay within their 1σ
Raise the USB edge | Pitch increases
With the USB edge pointing away from you, lower the right edge | Roll increases
Turn it 90° clockwise, seen from above | Heading increases by 90°
Turn it a full circle on the table | Heading returns to where it started
Raise it by 1 m | Altitude increases by about 1 m, then drifts with the weather

If something is off:

- Node keeps aligning: the board is moving, or its gyro offset exceeds `alignment.max_angular_rate`
- Heading turns by the wrong amount, or jumps: repeat the calibration, away from steel, magnets and
  other electronics
- Heading shifts when the Pi gets busy: its supply current moves the magnetic field by several µT.
  Calibrate under the load you will run with.
- Frequent IMU gaps: close graphical applications on the Pi, and enable real-time scheduling

Tune a copy of [`sense_hat.lua`](../../../navigation/ekf/config/sense_hat.lua), and pass its path
with `--config`. See [Tuning](../../../navigation/ekf/docs/tuning.md).
