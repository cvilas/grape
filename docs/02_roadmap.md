# Roadmap

See [Architecture](03_architecture.md) for how these fit together.

## Libraries

- [x] [Console IO](../modules/common/conio/README.md)
- [x] [Scripting](../modules/common/script/README.md)
- [x] [Logging](../modules/common/log/README.md)
- [x] [Serialisation](../modules/common/serdes/README.md)
- [x] [IPC](../modules/common/ipc/README.md)
- [x] [Joystick](../modules/common/joystick/README.md)
- [x] [Camera](../modules/camera/README.md)
- [x] [Clock](../modules/common/clock/README.md)
- [x] [Picam](../modules/rpi/camera/README.md)  
- [x] [Pisense](../modules/rpi/sense_hat/README.md)
- [x] [Plot](../modules/common/plot/README.md)
- [x] [Linalg](../modules/linalg/README.md)
- [ ] [Drake](../modules/experimental/drake/README.md)
- [ ] [AHRS](../modules/experimental/ahrs/README.md)
- [ ] Filters
  - [ ] signal processor [concept](https://concepts.godbolt.org/z/PjGb466cr)
  - [ ] Delay line
  - [ ] Low pass, high pass and notch filters
  - [ ] Differentiator
  - [ ] Integrator
- [ ] Scenegraph ([plan](../modules/experimental/scene/PLAN.md))
  - [ ] Clean up [poc](https://github.com/cvilas/scratch/tree/master/scenegraph/copilot)
  - [ ] Build scenegraph using data-oriented design
  - [ ] Extend to support asset loading using assimp
  - [ ] Design a text-based scenegraph description format using our scripting engine
  - [x] Support point clouds and Gaussian splats
- [ ] Robot model: kinematic trees, Jacobians, inverse kinematics, rigid body dynamics
- [ ] Control loop framework: periodic realtime task with probe monitoring and tuning
- [ ] Device interfaces: concepts with hardware and simulated implementations
- [ ] Trajectory generation: joint, Cartesian and SE(3) setpoint sources
- [ ] Simulator: dynamics-driven simulated devices on a simulation clock
- [ ] Advanced serialisation
  - [ ] Compile-time schema generation and ser-deser validation
  - [ ] Cross language [binding](https://godbolt.org/z/bYPcjMd9q) to functions for scripting
  - [ ] Plotting serialised topic data directly as `grape_plot --topics="/some/topic/name","/another/topic/name"`
- [ ] [Realtime control loop monitoring](../modules/probe/monitor/README.md)
- [ ] Audio support for [camera](../modules/camera/README.md)
- [ ] Integrate LLVM realtime sanitizer
- [ ] CANOpen
- [ ] Low latency telemetry and remote control
- [ ] [CI jobs](../.github/workflows/README.md)
- [ ] Optimise the [ring buffers](https://rigtorp.se/ringbuffer/)


## References

- [MuJoCo tutorials](https://pab47.github.io/mujoco.html)
- [3D graphics programming](https://pikuma.com/courses/learn-3d-computer-graphics-programming)
