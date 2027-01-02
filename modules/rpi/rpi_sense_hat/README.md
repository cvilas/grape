# README: sense_hat

## Brief

Interface to Raspberry Pi [Sense HAT v2](https://www.raspberrypi.com/documentation/accessories/sense-hat.html#about)

## Supported devices

- Joystick: Supported by upstream kernel. Works with [`grape::joystick`](../../io/joystick/README.md).  
- LED matrix: Supported in the Pi OS kernel as a framebuffer device. 
- IMU: [LSM9DS1](https://www.st.com/en/mems-and-sensors/lsm9ds1.html)
- Pressure sensor: [LPS25HB](https://www.st.com/en/mems-and-sensors/lps25hb.html)
- Humidity sensor: [HTS221](docs/hts221.pdf)

The i2c interface on the Pi must be configured for 400kHz

```bash
# In /boot/config.txt or /boot/firmware/config.txt:
dtparam=i2c_arm=on,i2c_arm_baudrate=400000
```

On Raspberry Pi 4 and older, configure the build with `-DTARGET_ARCH=armv8-a`.

## Driver

`grape_sense_hat_nav_driver` writes IMU, magnetometer and barometer samples to the shared-memory
rings of [nav_interface](../../navigation/nav_interface/README.md), for any state estimator to read.
With `--display=true` it also shows the estimator's attitude on the LED matrix, as a compass with a
bubble level. See [Running the EKF on the Sense HAT](./docs/ekf.md).

### Known limitations

- The I2C bus hangs at times, for an unknown reason. Each hang loses about 25 ms of samples, and adds
  to the driver's read errors. The driver assumes that the turn rate was constant meanwhile, so a hang
  during a fast turn adds an attitude error of a degree or so
- Hangs are more frequent while graphical applications run on the Pi: run them on
  [another host](../../navigation/nav_link/README.md)
- Heading from the magnetometer can be tens of degrees off while the board moves

## Developer notes

- [IMU](./docs/developer_notes_imu.md)
- [Display](./docs/developer_notes_display.md)
- [Ubuntu](./docs/developer_notes_ubuntu.md)

## References

- [Sense HAT documentation](https://www.raspberrypi.com/documentation/accessories/sense-hat.html)
- [STMicroelectronics platform independent drivers](https://github.com/STMicroelectronics/STMems_Standard_C_drivers)