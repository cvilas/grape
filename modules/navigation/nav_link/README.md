# README: nav_link

## Brief

Carries state estimates from a robot to other hosts on the network, for displays, planners and others.

## Design considerations

- Users of estimates work the same on the robot and on another host
- Depends on [nav_interface](../nav_interface/README.md) and [ipc](../../common/ipc/README.md): works with any estimator
- Either end, and the estimator, may start, stop and restart at any time
- Works well over Wi-Fi: only the newest estimate is sent, at a limited rate
- An estimate's age can be told on the receiving host. Needs clocks synchronised with NTP or PTP

## Usage

```bash
# On the robot, next to the estimator
grape_nav_pub [--rate=50]

# On another host
grape_nav_sub
grape_nav_hud
```

`grape_nav_sub` takes the place of the estimator on its host, so the two cannot run together there.
To tell robots on the same network apart, give each its own `--topic`.

## Network setup

- Set up every host for ['Network' mode](../../common/ipc/README.md#network-mode)
- Synchronise every host's clock with NTP or PTP
- On the Wi-Fi router, turn off IGMP snooping on every band
- On the robot, turn off Wi-Fi power saving:

```bash
sudo nmcli connection modify <name> 802-11-wireless.powersave 2   # permanently
sudo iw dev wlan0 set power_save off                              # now
```
