# QMotor control core

This module provides the initial control-program runner. It is not yet a replacement for QMotor:
the GUI, IPC transport, disconnect policy, persistent logging and legacy configuration migration
are not implemented.

Implement `ControlProgram`, configure it from a `grape::script::ConfigTable`, then construct a
`Runner` with a snapshot receiver. The program and its pinned variables must outlive the runner.
Pinned control variables must be mutable. A reserved `time` signal is registered automatically.
Signal names must be nonempty and unique; programs must not register another timestamp.

`start()` launches a Grape realtime thread. Queued parameter updates are applied before `start()`
and before each subsequent process step; snapshots are captured after each step. `stop()` joins
the thread and waits for the program's cleanup hook. A failed start or step also invokes cleanup.
The non-realtime owner must periodically call `flush()` and check `state()`. If the state is
`Fault`, call `rethrowError()` to obtain the exception and reset the runner to `Idle`. The owner
receives a cleanup exception in preference to a process exception; if both occur, the process
exception is also reported. An unconsumed fault is reported when the runner is destroyed. The owner
must stop the runner before destroying the program. Calls to runner lifecycle methods, `set()`,
`flush()` and `rethrowError()` belong to a single non-realtime owner thread. The snapshot receiver
must not throw; it is called while a probe buffer is being consumed.

The current update API accepts scalar `double` control signals. Snapshots can contain the numeric
types supported by `grape::probe`. Buffer overflow is counted by `droppedSnapshots()`; size the
snapshot buffer and flush frequently enough for the control rate. `duration_us = 0` runs until
stopped. Thread scheduling, device safety, watchdogs, and emergency stops remain the application's
responsibility; this runner alone is not a safety system.

See `examples/sine.cpp` and `examples/sine.lua` for a standalone, hardware-free example. Build
the `grape_qmotor_core_sine` example target and pass the Lua file as its argument.
