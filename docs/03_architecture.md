# Architecture

Status: direction, not a committed API. Module names marked *new* are provisional.

## Lineage

GRAPE is a modern successor to the Robotic Platform (RP) and QMotor, built at Clemson's
Controls and Robotics group around 2000:

- *Design and Implementation of the Robotic Platform*, Journal of Intelligent and Robotic
  Systems 39(1):105–129, 2004. [Project archive and paper](https://cvilas.github.io/clemson-archive/projects/rp/index.htm).
- QMotor: real-time control loops with logging, online parameter tuning and plotting.

RP integrated servo control, trajectory generation, task programs, a GUI and 3D simulation in
one C++ library, in one process, on one PC running QNX. Its arguments still hold: a homogeneous
system is easier to understand, extend and reuse than a distributed one, and hard real time
over a network needs special hardware.

What has changed since then:

| Then | Now |
|------|-----|
| Fixed manipulators in a work cell | Manipulators, drones, mobile robots; robots outdoors over kilometres |
| One PC, the robot attached by I/O boards | Embedded computers on the robot (e.g. Raspberry Pi 5), operators on other hosts, autopilots such as PX4 |
| QNX | Linux with `PREEMPT_RT` ([realtime](../modules/common/realtime/README.md)) |
| Class hierarchies, a global object registry, run-time type information | Concepts, composition, value types, explicit ownership, compile-time checks |
| Open Inventor, VRML | SDL3 GPU, a purpose-built [scenegraph](../modules/experimental/scene/PLAN.md) |
| Single-process client/server messaging | [ipc](../modules/common/ipc/README.md) (eCAL) across threads, processes and hosts |

## Principles

1. **Libraries first; deployment chooses process boundaries.** Every component is a library
   usable in-process. The realtime chain (devices, estimation, control) runs in one process,
   as in RP. Everything else (viewers, monitors, logging, perception) may run as separate
   services on the IPC bus, as in [write_applications](howto/write_applications.md). Moving a
   component across a process boundary means adding an adapter, not changing its interface.
2. **The realtime path is protected.** No allocation, locks, blocking I/O or exceptions on
   realtime threads. Non-realtime code talks to them through lock-free queues and buffers
   whose updates are applied at defined points in the control step.
3. **Real and simulated are interchangeable.** A simulated device implements the same
   interface as the hardware it replaces (RP's per-object simulation mode, by substitution).
   Time is injected, so the same control code runs against wall time or simulation time.
4. **Composition over inheritance.** Capabilities are concepts; implementations are
   ordinary types. A `main()` (the composition root) owns objects explicitly; there is no
   global object manager.
5. **Names connect the system.** Robot model links, scene nodes, monitored signals and IPC
   topics share one naming scheme, so a link's pose, its visual and its telemetry are found by
   the same name.
6. **One set of conventions.** Right-handed frames, SI units, world NED, body FRD, camera
   optical frame; `double` for poses. `grape::panic()` for unrecoverable errors,
   `std::expected` for everything else.

## Layers

Dependencies point downwards only.

```text
 Applications        experiment programs, teach pendant, ground station, test rigs
 ------------------------------------------------------------------------------------
 Operator tools      scene viewer   probe monitor   plot   camera view
 ------------------------------------------------------------------------------------
 Behaviour           trajectory generation, task sequencing
 Control             control loop framework, controllers, estimators, filters
 Models              robot model (kinematics, dynamics), scene, collision queries
 Devices             device concepts; hardware drivers; simulated devices; simulator
 ------------------------------------------------------------------------------------
 Foundation          base utils linalg statistics log script serdes ipc clock realtime
```

## Component map

| RP / QMotor | Successor | Module | Status |
|-------------|-----------|--------|--------|
| Math library (fixed-size, no allocation, `Transform`) | Linear algebra with frame tags | [linalg](../modules/common/linalg/README.md) | Done |
| `LowpassFilter`, `HighpassFilter`, `Differentiator`, `Integrator` | Signal processing blocks | *new* `filters` | Planned |
| Threads with priorities, `Barrier`, `ReaderWriterLock` | Scheduling, memory locking, lock-free buffers | [realtime](../modules/common/realtime/README.md), [base](../modules/common/base/README.md) | Done |
| `Client`, `Server` | Pub-sub and query across threads, processes, hosts | [ipc](../modules/common/ipc/README.md) | Done |
| Global configuration file | Lua configuration, `Config` structs | [script](../modules/common/script/README.md) | Done |
| QMotor `ControlProgram` | Control loop framework | *new*, with [probe](../modules/probe/concept/README.md) | Planned |
| QMotor logging, tuning, plotting | Controller/monitor, plots, data logging | [probe](../modules/probe/controller/README.md), [plot](../modules/common/plot/README.md), [log](../modules/common/log/README.md) | In progress |
| `ManipulatorModel`, `PumaModel`, `WAMModel` | Robot model: kinematic trees, Jacobians, dynamics | *new* `model` | Planned |
| `ServoControl`, `DefaultPositionControl` | Controller concepts and reference controllers | *new*, with control loop framework | Planned |
| `TrajectoryGenerator`, `DefaultTrajectoryGenerator` | Setpoint sources: joint, Cartesian, SE(3) | *new* `trajectory` | Planned |
| `Manipulator`, `Gripper`, `ForceTorqueSensor`, `ToolChanger` | Device concepts, drivers, simulated devices | *new* `devices`; [camera](../modules/io/camera/README.md), [joystick](../modules/io/joystick/README.md) exist | Partly |
| Per-object simulation mode, Open Inventor animation | Simulator driving simulated devices and the clock | *new* `sim`, [clock](../modules/common/clock/README.md) | Planned |
| Scene Viewer, object list, pop-up menus | Scenegraph and viewer | [scene](../modules/experimental/scene/PLAN.md), [splat](../modules/common/splat/README.md) | In progress |
| Teach pendant | Application on joystick, trajectory, viewer | — | Later |

## Components

### Foundation

Exists. The pieces the rest relies on: `linalg` for fixed-size, `constexpr` mathematics with
compile-time frame tags; `realtime` for scheduling; `base` for `FIFOBuffer`, `Error` and
`Exception`; `clock` for a `std::chrono`-like clock driven by a broadcaster, which lets
simulation time replace wall time; `script` for configuration; `ipc` and `serdes` for
communication.

### Devices *(new)*

A device is hardware the robot reads or commands: joint actuators, IMUs, grippers,
force/torque sensors, cameras, joysticks, or an autopilot such as PX4.

- Each capability is a concept, e.g. `JointActuators` (read joint state, write commands),
  `Imu`, `Gripper` (`open`, `close`, `relax`), `ForceTorqueSensor`.
- Each has a hardware driver and a simulated implementation. Configuration chooses which.
- Drivers that must be shared, or that run on another processor, sit behind an IPC adapter;
  this is QMotor's hardware server, without changing the device's interface.
- An autopilot is a device too: it provides vehicle state and accepts setpoints. On drones,
  PX4 closes the flight loops; GRAPE supervises it, sending setpoints and tracking state.

### Robot model *(new)*

A kinematic tree of links and joints, generalising RP's `ManipulatorModel` beyond
manipulators.

- Joints: fixed, revolute, prismatic and floating (6-DOF), so one model covers arms, drones
  and mobile bases.
- Algorithms: forward kinematics, geometric Jacobians, numerical inverse kinematics, and rigid
  body dynamics (recursive Newton–Euler for inverse dynamics, composite rigid body for the
  mass matrix, articulated body for forward dynamics in simulation). Reference: Featherstone,
  *Rigid Body Dynamics Algorithms*.
- Sized at compile time where the degrees of freedom are known, as RP's
  `DefaultTrajectoryGenerator<6>` was; no allocation in realtime evaluation.
- Described in Lua. Link names are scene node names.
- Kept separate from the scene. Both are trees of frames, but the model has joints, inertias
  and Jacobians and runs in the control loop; the scene is visual and runs in the viewer. The
  model writes link poses to named scene nodes.

### Control loop framework *(new)*

The successor to QMotor's `ControlProgram`: a periodic realtime task with monitoring and
tuning built in. Each step follows the order set by the
[probe requirements](../modules/probe/controller/docs/requirements.md):

```text
apply queued parameter and command changes      (probe sync)
read devices -> estimate state -> compute control -> write devices
capture a record for monitoring                 (probe snap)
publish poses to the scene's update queue       (non-blocking)
```

- Driven by a clock: wall time on hardware, the simulator's clock in simulation.
- Controllers are concepts (`update(state, setpoint, dt) -> command`), as RP's
  `ServoControl` was an interface; a manipulator can switch controllers at runtime.
- Runs headless; monitoring and visualisation attach and detach without affecting timing.

### Trajectory generation *(new)*

The successor to RP's `TrajectoryGenerator`: a setpoint source sampled by the control loop.

- Joint-space and Cartesian interpolation through via points with blending, as RP's
  `DefaultTrajectoryGenerator`; SE(3) paths for vehicles.
- Sampling is realtime-safe. Planning or replanning runs off the realtime thread and hands
  over a new trajectory atomically.
- Generic over the robot model's degrees of freedom.

### Simulation *(new)*

- Steps robot models (forward dynamics) and simulated devices, and broadcasts the clock, so
  control code runs paused, stepped, or faster or slower than real time.
- Contact-rich physics goes through an adapter to an external engine (MuJoCo is a candidate),
  not into the robot model or the scene.
- Uses the scene's collision and distance queries for clearance and contact checks.

### Scene and viewer

The successor to RP's Scene Viewer: named frames driven by live state, multiple views,
annotations, sensor data, collision and distance queries, and a remote viewer over IPC. See
the [scenegraph plan](../modules/experimental/scene/PLAN.md).

### Monitoring and logging

[probe](../modules/probe/concept/README.md) is the successor to QMotor's tuning and plotting:
the controller side registers watchable and controllable signals in the plant; the monitor
plots, tunes, records and replays them, locally or remotely. [log](../modules/common/log/README.md)
handles text logs; data logging is planned.

### System composition

RP created objects by class name from a global configuration file (`[leader] class Puma560`)
through `ObjectManager::createDerivedObject()`. The successor:

- Lua configuration names each component and selects its implementation (hardware or
  simulated) and settings, populating `Config` structs.
- `main()` constructs components from configuration and owns them. Lookup by name is
  explicit, not global.
- Map implementation names to constructors with explicit registration until C++26 static
  reflection is available in GRAPE's toolchains, then reflect instead.

## Threads and timing

As in RP, priority separates time-critical from interactive work; unlike RP, no lower-priority
component can block a higher one.

| Work | Priority | Communicates via |
|------|----------|------------------|
| Device I/O and control step | Highest, `SCHED_FIFO` | Device drivers; lock-free queues out |
| Estimation, trajectory sampling | Within the control step | — |
| Planning, perception | Normal | Atomic handover of new trajectories |
| Scene update, rendering, monitoring | Lowest | Drains queues at its own rate |
| Remote tools | Other processes or hosts | `ipc` |

## Build order

Each step yields something runnable and visible:

1. **Scene and viewer** (in progress): gives every later step a way to be seen.
2. **Robot model**: a robot described in Lua, animated in the viewer from joint values.
3. **Control loop framework and devices**: simulated devices first, with probe monitoring;
   then one real device.
4. **Trajectory generation**: RP's pick-and-place example, in simulation, then on hardware.
5. **Simulation**: dynamics-driven simulated devices on a simulation clock.
6. **Distribution**: remote viewer and monitor, hardware servers over IPC.

## Open questions

- Realtime targets: latency and jitter budgets on Raspberry Pi 5 with `PREEMPT_RT`.
- Name syntax shared by models, scene, signals and topics: flat or hierarchical.
- Physics engine for contact simulation, and how it shares models with GRAPE.

## Decisions

- Drones: PX4 closes the flight loops; GRAPE supervises it as a device.
- IPC: eCAL ([ipc](../modules/common/ipc/README.md)) for now; Zenoh
  ([ipc2](../modules/experimental/ipc2/README.md)) remains experimental.
