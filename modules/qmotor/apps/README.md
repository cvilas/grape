# QMotor process and GUI proof of concept

This proof of concept runs the control program and graphical monitor in separate processes. The
controller uses `grape::realtime::Thread`, `grape::probe::Controller`, and Grape's IPC publishers
and subscriber. The monitor can start after the control process, displays watch signals using
`grape::plot`, and uses SDL3/ImGui for run/stop and scalar-double parameter controls. The GUI has
separate control and plot windows; Grape plot forwards SDL events to the ImGui window so each
processEvents call can safely dispatch both windows' events.

Build `grape_sine_controller` and `grape_monitor` with the `qmotor_apps` module enabled. Launch
both processes with the same Lua config:

```sh
./build/native/bin/grape_sine_controller modules/qmotor/core/examples/sine.lua
./build/native/bin/grape_monitor modules/qmotor/core/examples/sine.lua
```

The monitor can be launched before or after the controller. It waits for the configured IPC
prefix and shows the connection state, run state, dropped snapshots, live control parameters and
selectable plots. The controller publishes metadata periodically so a newly launched monitor can
discover an already-running program.

Set `control.disconnect_policy` to `"stop"` to stop the active run when the last telemetry
subscriber disconnects, or `"continue"` to leave it running. This policy is static: restart the
controller to change it. A later monitor can reconnect and explicitly start a stopped run. The
policy uses the telemetry publisher's subscriber count; a monitor that remains subscribed but
stops consuming data is not treated as disconnected.

The initial wire protocol is versioned, bounded, and sends numeric samples as doubles. It supports
live updates only for scalar `double` control signals; other supported probe types remain
display-only. The sample sine controller is fixed in the executable rather than loaded as a plugin.
Authentication, production network configuration, reliable command acknowledgements,
archives/replay, and safety-rated stop behavior are out of scope for this POC.
