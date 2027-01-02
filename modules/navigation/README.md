# Navigation

Estimates the position, velocity and attitude of a robot, and shares the result with displays,
planners and other hosts.

## Architecture

Boxes are programs, and cylinders are shared-memory rings. Dashed boxes do not exist yet.

```mermaid
flowchart TB
  subgraph robot [Robot]
    hat["<b>grape_sense_hat_nav_driver</b><br>IMU, magnetometer, barometer"]
    gnss["GNSS driver"]
    sim["<b>grape_ekf_sim</b><br>simulated flight, in place of drivers"]
    samples[("Sensor rings<br>nav_imu, nav_mag, nav_baro, nav_gnss, nav_gnss_heading")]
    ekf["<b>grape_ekf_node</b><br>state estimator"]
    estimate[("Estimate ring<br>nav_estimate")]
    led["LED compass<br>part of the Sense HAT driver"]
    hud["<b>grape_nav_hud</b><br>head-up display"]
    pub["<b>grape_nav_pub</b><br>sends the newest estimate"]
  end
  subgraph remote [Another host]
    sub["<b>grape_nav_sub</b><br>receives estimates"]
    estimate2[("Estimate ring<br>nav_estimate")]
    hud2["<b>grape_nav_hud</b><br>head-up display"]
    planner["Route planner"]
  end

  hat --> samples
  gnss -.-> samples
  sim --> samples
  samples --> ekf
  ekf --> estimate
  estimate --> led
  estimate --> hud
  estimate --> pub
  pub == network ==> remote
  sub --> estimate2
  estimate2 --> hud2
  estimate2 -.-> planner

  classDef planned stroke-dasharray: 5 5
  class gnss,planner planned
```

- **Programs on a host meet only at the rings**: any of them can be replaced or restarted without
  the others.
- **Estimates look the same on every host**: a display or planner does not know where the estimator
  runs.
- **Modules depend on [nav_interface](./nav_interface/README.md), not on each other**: it defines
  the rings and what they carry.

## Running everything

Programs are in `build/<preset>/bin`. Start each in its own terminal, in any order, and stop it with
ctrl-c.

On the robot, a Raspberry Pi with a Sense HAT:

```bash
grape_ekf_node --config=ekf/sense_hat.lua
grape_sense_hat_nav_driver --mag_offset=x,y,z    # --display=true shows a compass on the LEDs
grape_nav_pub
```

On every other host that needs the estimates:

```bash
grape_nav_sub
grape_nav_hud
```

- **First time**: [set up the Sense HAT and calibrate its magnetometer](../rpi/rpi_sense_hat/docs/ekf.md),
  which gives the `--mag_offset`, and [set up the network](./nav_link/README.md#network-setup)
- **When the EKF node starts**: keep the robot still for a few seconds
- **On each host**: run only one of each program that writes to a ring (see the diagram)
- **After a restart**: the other programs reconnect by themselves, over the network in about 5 s

If the head-up display shows red flags:

1. On the robot, check that all three programs run: `pgrep -a grape_`. The EKF node should print an
   estimate every second
2. On the display's host, check that `grape_nav_sub` runs and prints `Matched` with the robot's name.
   If it does not, check the [network setup](./nav_link/README.md#network-setup)
3. If `grape_nav_sub` prints errors, build both ends from the same commit
4. Check that both clocks are synchronised: `timedatectl`. Half a second of difference can make every
   estimate look old

## Modules

Module | Role | Programs
-------|------|---------
[nav_interface](./nav_interface/README.md) | Defines samples, estimates, and the rings that carry them | -
[ekf](./ekf/README.md) | Estimates state from sensor samples | `grape_ekf_node`, `grape_ekf_sim`
[nav_display](./nav_display/README.md) | Shows estimates | `grape_nav_hud`
[nav_link](./nav_link/README.md) | Carries estimates to other hosts | `grape_nav_pub`, `grape_nav_sub`
[rpi_sense_hat](../rpi/rpi_sense_hat/README.md) | Reads the sensors of a Raspberry Pi Sense HAT | `grape_sense_hat_nav_driver`

## TODO

- [ ] onboard data logging (drake)
- [ ] performance tuning for robot platform (drone, mobile robot)
- [ ] map display (current location, bread crumb trail, extendable to display routing, etc)
