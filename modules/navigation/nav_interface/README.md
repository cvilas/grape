# README: nav_interface

## Brief

The interface between sensor drivers, state estimators and their users.

Navigation is meant as in aerospace (guidance, navigation and control): estimating position, velocity
and attitude. Robotics calls it localisation or state estimation.

## Design considerations

- Drivers and estimators depend on this module, not on each other
- Plain data structures in SI units, with coordinate frames checked at compile time
- Shared-memory rings carry samples and estimates between processes
- Header-only

## Contents

- [Samples, estimates and frames](./include/grape/nav_interface/types.h)
- [Rings](./include/grape/nav_interface/rings.h)
- [Estimate monitor](./include/grape/nav_interface/estimate_monitor.h): the newest estimate, for displays
- [Rotation helpers](./include/grape/nav_interface/so3.h)
- [Pressure altitude](./include/grape/nav_interface/atmosphere.h)

## Users

- Writes samples: [Sense HAT driver](../../rpi/rpi_sense_hat/README.md), EKF simulator
- Reads samples, writes estimates: [EKF node](../ekf/README.md)
- Reads estimates: [head-up display](../nav_display/README.md), Sense HAT LED display
- Carries estimates to other hosts: [nav_link](../nav_link/README.md)
