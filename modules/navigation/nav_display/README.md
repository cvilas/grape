# README: nav_display

## Brief

Graphical displays of navigation state.

## Design considerations

- Reads state estimates from [nav_interface](../nav_interface/README.md): works with any estimator
- The estimator may start, stop and restart at any time
- Looks like flight instruments, which are designed to be read at a glance
- Without recent data, instruments are blank and flagged in red: an old value is never shown as current
- Red is for warnings only, and always comes with words: not everyone can tell it from green
- Runs at the display's refresh rate on a Raspberry Pi 4, and draws only when there is something new
- Needs SDL and SDL_ttf only

## Head-up display

![Head-up display](./docs/hud.png)

```bash
grape_nav_hud
```

A red flag on every instrument means that no state estimate arrived in the last 0.5 s:

![Head-up display without data](./docs/hud_no_data.png)

`F11` toggles full screen, and `Esc` quits. To show the estimates of another host, use
[nav_link](../nav_link/README.md).

Where | What
------|-----
Centre | Aircraft symbol, in front of the sky (blue), ground (brown) and pitch ladder (degrees, dashed below the horizon)
Top | Bank angle, marked at 10°, 20°, 30°, 45° and 60°
Left | Ground speed (m/s)
Right | Altitude (m), and vertical speed (m/s, up to ±5 on the bar)
Bottom | Heading (degrees; tens of degrees on the scale)

To see it without sensors, run the [EKF](../ekf/README.md) on simulated flight:

```bash
grape_ekf_node    # terminal 1
grape_ekf_sim     # terminal 2
grape_nav_hud     # terminal 3
```
