# GNSS options

Dual-antenna GNSS receivers that could be added next to the Sense HAT, to give the
[EKF](../../../navigation/ekf/README.md) position, velocity, and a heading that magnetic disturbances
do not affect. None has been tested yet.

Receiver | Price | Heading accuracy, antennas 1 m apart | Rate | Notes
---------|-------|--------------------------------------|------|------
[ArduSimple simpleRTK 4 Dual](https://www.ardusimple.com/product/simplertk-4-dual/) (u-blox ZED-X20D) | €299, or €399 as a [kit](https://www.ardusimple.com/product/simplertk-4-dual-rtk-starter-kit/) with two antennas | 0.14° | 10 or 25 Hz: sources disagree | **First choice**
[Holybro H-RTK UM982](https://holybro.com/products/h-rtk-um982) ([Unicore UM982](https://en.unicore.com/products/detail/24)) | $250 with two antennas | 0.1°; some resellers state 0.2-0.4° | 20 Hz | Cheapest complete set
[SparkFun LG580P](https://www.sparkfun.com/sparkfun-quadband-gnss-rtk-with-heading-breakout-lg580p-qwiic.html) (Quectel LG580P) | $250 without antennas | 0.1° | Not found | USB-C
[ArduSimple simpleRTK3B Heading](https://ardusimple.com/product/simplertk3b-heading) (Septentrio mosaic-H) | From about €699 without antennas | 0.15° | 50 Hz | More than needed

Prices and figures are the vendors', as of January 2027.

## Before buying

- Confirm that the receiver reports heading together with its accuracy, and at what rate: the EKF
  needs both heading and accuracy
- Confirm that it sends data over USB: the Sense HAT covers the Pi's GPIO header
- Check the space for the antennas: heading error grows as they get closer, to roughly 0.3° at 0.5 m.
  Below about 0.3 m, dual-antenna heading may not be worth it

## Installation

- Fix both antennas rigidly, with a clear view of the sky. They do not work indoors
- Heading needs no correction service. Position is good to a metre or two without one, and to
  centimetres with RTK corrections

## Software

- To write: a driver that fills `GnssSample` and `GnssHeadingSample`
  ([types.h](../../../navigation/nav_interface/include/grape/nav_interface/types.h))
- To configure: `gnss.antenna` and `gnss_heading.baseline`, the antenna positions, and the delays. See
  [`ekf.lua`](../../../navigation/ekf/config/ekf.lua)
