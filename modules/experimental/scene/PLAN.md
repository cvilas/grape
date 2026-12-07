# Scenegraph: design and implementation plan

Status: proposal, not an implemented API. Intended module: `modules/experimental/scene`.

## Purpose

Build a modern C++ scenegraph for visualising robots, their sensor data and their environment
in GRAPE: named frames driven by live robot state, several camera views, lights, sensor data
and 3D annotations. It is not a game engine. It is also an educational project: make the
trade-offs and measurements visible, not just the result. Draw on Open Inventor's
compositional model, actions, picking and examiner interaction, without reproducing its
implementation or requiring file/API compatibility.

This is the visualisation layer of a modern successor to the Robotic Platform (see
references), broadened from manipulators to robots in general. Its Scene Viewer drew every
physical object at its mounting location and kept the 3D scene in step with hardware or
simulated state; keep that. Drop its coupling: there, each device class supplied its own
Open Inventor model. Here the scene knows nothing about devices; adapters bind device or
simulation state to named nodes, so a device behaves the same whether real or simulated.

Integrate with `grape::script` for static scene descriptions, `grape::linalg` for mathematics,
and SDL3 GPU via an evolution of `grape::splat`. Support x86-64 and AArch64. Make physics
integration possible without binding the core to a particular engine.

### Initial scope

- Editable hierarchy of nodes with local transforms, reusable visual resources and stable
  runtime identities; scene queries and a minimal viewer.
- Meshes, point clouds and Gaussian splats, with a staged path to mixed scenes.
- A versioned, validated Lua scene description, and a C++ construction API.
- Measured performance and documented conventions, failure modes and limitations.

Not initial goals: Open Inventor binary/source compatibility, a general game engine or ECS,
keyframe/skeletal animation or behaviour scripting, an editor, asset streaming, distributed
scene replication, general-purpose physics, robot description import (URDF/SDF), time-stamped
transform history, or exact compositing of all transparent surfaces. Programmatic pose updates,
per-frame replacement of dynamic data (point clouds, lines, images), and streaming node
updates to a remote viewer that loaded the same scene are in scope. Add features when an
example motivates them.

## Requirements

Priority: **Must** for the first usable viewer, **Should** soon after, **Could** when an
example needs it. Milestone numbers refer to [Milestones](#milestones-and-acceptance-criteria).

| ID | Area | Requirement | Priority | Milestone |
|----|------|-------------|----------|-----------|
| R1 | Frames | Nodes may have names, unique within a scene; look up a node by name. | Must | 1 |
| R2 | Frames | Set local transforms of named nodes at runtime, singly or in batches, to animate objects. | Must | 1 |
| R3 | Frames | Query the transform between any two nodes (`target_from_source`). | Must | 1 |
| R4 | Frames | Per-node visibility (inherited) and tags to filter rendering and picking, e.g. hide `collision`. | Must | 2 |
| R5 | Frames | Submit updates from other threads, including realtime control loops without locking or allocating (e.g. via `grape::FIFOBuffer`); apply them at the update boundary. | Must | 3 |
| R6 | Views | Camera attachments on nodes, so a camera can ride on a robot link. | Must | 2 |
| R7 | Views | Several simultaneous views, each bound to a camera: viewports in one window, then multiple windows sharing GPU resources. | Must / Should | 2 |
| R8 | Views | Perspective (vertical FOV) and orthographic projection; pinhole intrinsics (fx, fy, cx, cy, image size). | Must / Should | 2 |
| R9 | Views | Examiner camera independent of scene cameras; can jump to a scene camera's pose. | Must | 2 |
| R10 | Views | Offscreen render and readback of colour and depth for any camera (headless tests, synthetic images). | Should | 2 |
| R11 | Lights | Light attachments: directional, point, spot; ambient term; default headlight when none exist. | Must / Should | 2 |
| R12 | Lights | Shadows. | Could | — |
| R13 | Annotations | Text label anchored to a node plus offset; billboarded, constant pixel size; depth-tested or always on top. | Must | 3 |
| R14 | Annotations | Image label anchored the same way; image content replaceable at runtime (icons, live camera frames). | Should | 3 |
| R15 | Annotations | Optional leader line from label to anchor; labels pickable, reporting their node. | Could | 3 |
| R16 | Geometry | Axes triad per node (RGB = XYZ), togglable and scalable. | Must | 2 |
| R17 | Geometry | Built-in primitives: box, sphere, cylinder, capsule, arrow, ground grid. | Must | 2 |
| R18 | Geometry | Lines and polylines with per-vertex colour, replaceable per frame (paths, trajectories, rays). | Must | 3 |
| R19 | Geometry | Dynamic point clouds replaced per frame, coloured by RGB or a scalar (intensity, height). | Must | 3 |
| R20 | Geometry | Triangle meshes from files (STL, OBJ initially). | Should | 2 |
| R21 | Geometry | Gaussian splat environments mixed with meshes and points. | Should | 5 |
| R22 | Geometry | Per-node colour override for highlighting (selection, state). | Should | 2 |
| R23 | Queries | Picking per view returns node, world point, normal and distance. | Must | 2 |
| R24 | Output | Capture a view to an image file. | Should | 2 |
| R25 | Conventions | Right-handed frames, SI units. Defaults: world NED (X north, Y east, Z down), body FRD (X forward, Y right, Z down), camera optical (Z forward, X right, Y down). | Must | 0 |
| R26 | Loading | Versioned Lua scene description equivalent to the C++ API. | Must | 4 |
| R27 | Integration | Optional pose-source adapter (physics, robot state, IPC) outside the core. | Should | 7 |
| R28 | Conventions | Kilometre-scale outdoor scenes without visible jitter or precision loss in transforms and picking. | Must | 1, 2 |
| R29 | Collision | Collision shape attachments, separate from visuals: sphere, capsule, box, convex hull, triangle mesh, point set. | Must | 6 |
| R30 | Collision | Distance query with a cutoff: nearest object within `max_distance`, its distance and closest points, filtered by tags. | Must | 6 |
| R31 | Collision | Overlap test of a node's shapes against the scene, skipping allowed pairs (e.g. adjacent robot links). | Must | 6 |
| R32 | Collision | Distance queries against point clouds replaced per frame. | Should | 6 |
| R33 | Collision | Allocation-free query path, usable from a realtime control loop. | Should | 6 |
| R34 | Collision | Penetration depth, swept (continuous) queries, signed distance fields. | Could | — |
| R35 | Viewer | Node list showing name, tags and status; application-supplied actions per node from the list or a pick (successor to the Robotic Platform's object list and pop-up menus). | Should | 3 |
| R36 | Integration | Remote viewer: load the same scene description and apply named-node updates received over `grape::ipc`, e.g. a ground station watching a drone. | Should | 7 |

## Architectural direction

Keep dependencies one-way; names and packaging below are provisional:

```text
Lua file --[scene loader]--> Scene <--[C++ API / physics adapter]-- application
                               |
                     update transforms and bounds
                               |
              query / extract immutable render snapshot
                               |
          SDL GPU frame renderer: mesh / point / splat passes
```

1. **Scene core** owns topology, identities, local transforms, attachments and resource
   references. It must not depend on SDL, Lua, a physics engine or a window.
2. **Loader** evaluates a trusted Lua file through `grape::script`, validates a versioned
   schema and builds a scene transactionally. Runtime scene objects do not retain Lua state.
3. **Evaluation and queries** compute world transforms and bounds and support traversal,
   search and picking without requiring a GPU. Renderer-facing extraction produces a
   self-consistent snapshot for a particular view.
4. **Renderer and viewer** own GPU resources, frame orchestration, presentation and input.
   The renderer consumes a snapshot, not mutable scene nodes. An examiner-style controller is
   separate from the camera data and can be reused independently.
5. **Adapters** translate external systems' identities and coordinates. Physics remains
   authoritative for simulated bodies; the scene remains authoritative for visual hierarchy.

Use explicit ownership and RAII. Keep the public model independent of its storage: start with
compact indexed storage, measure, and introduce SoA, parallelism or specialized structures
only where workloads benefit. Avoid baking renderer or SDL types into the scene API.

## Core contracts to settle first

These are recommended starting choices, subject to experiments, not compatibility promises.
Record any changes and rationale in the module's design documentation.

### Topology, identities and resources

- Begin with a rooted forest: each node has at most one parent; reject self-parenting and
  cycles. Share mesh, material and splat *resources*, not mutable graph nodes. General DAGs
  and prototype instances are later experiments because transforms and picks become
  path-dependent.
- The scene owns nodes. Use scene-scoped typed handles with generations; reject stale handles
  and handles from another scene. Specify generation wraparound and move/destroy behavior
  when choosing the representation. A handle is not an owning pointer or a persistent file ID.
- Nodes may have names, unique within a scene, as robot frame names are. Handles remain the
  runtime identity: resolve a name once and keep the handle for frequent updates. Scene files
  refer to nodes by name, checked for duplicates and dangling references.
- Define deletion explicitly: initially remove the entire subtree and invalidate its handles;
  resources outlive attachments according to their own ownership policy.
- Reparenting defaults to preserving the local transform. Provide a separate preserve-world
  operation only with a defined failure for a non-invertible parent. A failed operation
  must not leave the hierarchy partially modified.
- A scene can hold visual, camera and light attachments without creating a class for every
  node type. Material overrides, if added, must be scoped and explicit rather than inherited
  through order-dependent traversal state.

### Geometry and coordinate conventions

- All frames are right-handed. Default to a local NED world, FRD bodies and optical-frame
  cameras (R25); optical is FRD with axes permuted, so a forward-looking camera is a fixed
  rotation from its body. Document units, angle units, vector and matrix multiplication
  order, quaternion component order and composition. Use SI units at public interfaces.
- The core composes transforms without assuming an up direction. The world's up axis (default
  -Z) is scene metadata, read by the examiner camera, ground grid and height colouring; a
  scene may also record an optional geodetic origin for its local NED frame.
- Define the optical frame's conversion to the renderer's view, clip-space and depth
  conventions once, at the renderer boundary.
- `grape::linalg` uses passive rotations and destination/source frame tags. Graphics commonly
  expresses active transforms; define the conversion once and test it using basis vectors.
  `splat::rotationOf()` is existing prior art. Compile-time frame tags cannot identify an
  arbitrary runtime node: define the boundary between typed application frames and runtime
  scene transforms rather than implying otherwise.
- Define `world_from_child = world_from_parent * parent_from_child`, with the precise
  representation and multiplication convention documented. Distinguish rigid poses from
  general affine visual transforms. Non-uniform scale plus rotation can produce shear; use
  affine world transforms rather than assuming every result decomposes to TRS.
- Define treatment of zero scale, singular inverse, reflections, non-finite inputs, normal
  transforms and empty bounds. Rigid physics poses must not silently absorb scale or shear.
- Use conservative enclosing bounds for culling and intersection. Splat's percentile-based
  framing bounds are useful for view-all, but are not conservative culling bounds.
- Support outdoor robots travelling kilometres (R28), generalising what `splat` already does:
  - `splat::Scene` stores `float` positions relative to a `double` origin (their mean). In the
    scenegraph each node is such an origin: vertex and point data stay `float` in node-local
    coordinates, and local and world transforms are `double`.
  - `splat` renders in origin-relative coordinates, which works for one asset. Several
    distant assets need camera-relative transforms composed in `double` at extraction, then
    converted to `float` for the GPU.
  - Reuse `splat`'s reversed depth (`near / depth`, `D32_FLOAT`, cleared to 0, no far plane)
    for all depth-tested passes.
- The world is a flat local NED plane; geodetic conversion belongs to applications or
  adapters. Document the error of a single tangent plane (about d²/2R: ~8 m at 10 km).
- Test precision with a scene offset tens of kilometres from the origin: picking, transforms
  and rendered images must match the same scene near the origin within stated tolerances.

### Updates, concurrency and errors

- Initially use a single writer and an explicit update/extraction boundary. No concurrent
  mutation during traversal; immutable snapshots may be consumed separately after extraction.
  Other threads submit updates to a queue drained by the writer at that boundary (R5).
  Specify snapshot/resource lifetime and GPU frames-in-flight ownership when implementing it.
- Dirty local transforms propagate to dependent descendants; resource and local-bound changes
  invalidate affected world bounds. Correctness comes first: compare incremental results
  against a full recomputation, including reparent and deletion.
- Follow GRAPE's error conventions (`grape/exception.h`, `grape/error.h`):
  - `grape::panic()` (throws `grape::Exception`) for unrecoverable errors, where the only
    course of action is to log diagnostics and exit: programming errors such as stale or
    foreign handles and broken invariants, and failure to create the GPU device or window.
  - `std::expected<T, E>` for everything else: name lookup misses, duplicate names, cycles,
    non-invertible parents, non-finite inputs, unsupported operations, schema and asset
    errors. `E` is a module-scoped error enum where callers branch on the cause (as in
    `ipc`, `script`), otherwise `grape::Error`.
  - No failure leaves the scene partially mutated. Loader diagnostics include file and
    logical field path; `grape::Error`'s fixed 128-character message may be too short for
    them, so decide at M4 whether the loader needs a richer error type.

## Inventor-inspired interface

Treat the following as a design sketch, not a committed signature:

```cpp
Scene scene;
auto robot = scene.createNode("robot");
auto arm = scene.createNode("arm", robot);
scene.setLocalTransform(arm, arm_pose);
scene.attachMesh(arm, arm_mesh, arm_material);
auto hits = scene.raycast(ray);
```

Keep the valuable ideas of actions (bounds, picking, searching, render extraction) while
allowing ordinary algorithms and typed results instead of forcing a virtual `draw()` on every
node. Picking should report node identity, distance and relevant primitive details; specify
coordinate frame, ordering, filtering, and behavior for non-invertible transforms. Define
mesh and point-cloud picking first; Gaussian picking should document its approximation.

## Loading and asset policy

The existing `ConfigScript` executes Lua and opens the standard libraries: scene files are
**trusted code**, not a safe data format for untrusted input. Do not claim sandboxing.
Untrusted input requires a separately designed isolation and resource-limiting strategy.

Define a small schema with a version, scene metadata/conventions, resources and nodes.
Document required and optional fields, numeric ranges, local-transform representation,
reference rules, and asset paths resolved relative to the scene file. Expressions and reuse
are allowed at authoring time; the result is validated data. State how unsupported schema
versions and missing resources fail. Validate the entire input before publishing a scene,
with file and logical field path in errors. Specify limits and reject non-finite values; a
limit does not make executable Lua safe.

Start with the capabilities of `ConfigTable` (including zero-based C++ array reads); extend
`grape::script` only if a concrete schema needs it. Demonstrate the same scene built via C++
and Lua and compare their evaluated transforms, resources and bounds.

## Rendering and splat integration

`grape::splat` already supplies SDL GPU plumbing, an examiner camera, point and Gaussian
paths, async sorting and on-demand redraw. Its current renderer owns its window and GPU
device, and the Gaussian path sorts on the CPU and draws without a depth buffer. Its
shaders are currently embedded SPIR-V, so its documented backend requirement is Vulkan.

- Establish one device, window ownership model and frame submission path for a mixed scene.
  Extract a shared facility only where the second consumer establishes a useful boundary;
  do not duplicate device ownership or build a speculative graphics framework.
- Start with opaque meshes and depth-tested point clouds, then bring in splats as a
  specialized render path. Design resource upload, cycling and in-flight lifetimes explicitly.
- For opaque mesh/splat mixing, define how the opaque depth buffer is read and how splats
  are depth-tested without inappropriate depth writes. Verify near/far occlusion with
  reproducible images. Preserve and document the existing sort approximation.
- Transparent meshes interleaved with Gaussians are not solved by simply sorting objects or
  rendering one category first. Document the initial limitation; evaluate a more general
  method only with a concrete requirement and visual error/performance evidence.
- Render on demand when appropriate. Camera, window, scene, assets and asynchronous sort
  completion must each trigger invalidation; continuous animation must request frames.
- Initially target the existing Vulkan/SPIR-V path. Metal/D3D12 portability requires a
  shader build/distribution strategy and backend validation; SDL GPU alone does not provide
  portable shader binaries.

## Physics interoperability

Keep a small optional adapter outside the core and prove it with a fake body-pose source
before choosing a real physics engine.

- Bind external body IDs to node handles; handle removed bodies and stale nodes explicitly.
- State the authoritative direction and timing: at a fixed simulation/render synchronization
  point, read world-space rigid body poses, convert to node-local coordinates using the
  evaluated parent, then update the scene. Applications own synchronization/interpolation.
- Define units, axes, handedness and quaternion conversion at the adapter boundary. Reject
  non-invertible or unsupported scaled/sheared parents rather than silently misplacing bodies.
- Separate collision shapes from visual geometry and resources. No physics types, ownership,
  callbacks or simulation step in the scene core.

## Collision and distance queries

A query module outside the scene core reads world transforms and collision shapes; it has no
GPU dependency. The main question it answers is "is anything within my margin, and where?"

- **Shapes.** Approximate robots by unions of spheres and capsules (boxes and convex hulls
  where needed); the approximation error becomes a stated margin. Environments use triangle
  meshes and point sets. Shapes are `float` in node-local coordinates. Splats are treated as
  points with a conservative radius (e.g. 3σ of the largest axis), skipping near-transparent
  ones; document the approximation.
- **Two-level bounding volume hierarchy.** Each asset has an AABB BVH in its local frame,
  built once and shared by every instance. The scene has a dynamic AABB tree over instances,
  refitted from the existing dirty-transform propagation. Transform the query into the asset's
  frame (`double`, then `float`), never the asset into world coordinates, so kilometre-scale
  coordinates stay out of `float` arithmetic.
- **Queries with a cutoff.** `max_distance` prunes the traversal, which is where the speed
  comes from; an unbounded nearest query costs more and is rarely needed. Overlap is
  distance ≤ 0. Picking uses the same hierarchies.
- **Narrow phase.** Closed forms for sphere and capsule pairs (segment–segment distance), GJK
  for convex shapes, closest point on triangle for meshes, points as BVH leaves.
- **Live point clouds.** Insert per-frame sensor points into a sparse voxel hash grid instead
  of rebuilding a hierarchy; nearest search visits neighbouring cells.
- **Self-collision.** An allowed-pairs table skips links that may touch.
- **Realtime use.** Queries do not allocate: fixed-size traversal stack, caller-provided
  result storage, `std::expected` for errors and no exceptions on the query path.
- **Later, if measured need arises.** Penetration depth (EPA), swept queries against fast
  motion tunnelling through thin obstacles, and a sparse Euclidean signed distance field for
  O(1) clearance and gradients at control rates.
- Implement the BVH, narrow phase and GJK in GRAPE (reference: Ericson, *Real-Time Collision
  Detection*). An external library such as Coal or FCL may serve as a test oracle only.

## Milestones and acceptance criteria

Each milestone should include an example, focused tests and a short explanation of decisions
and limitations. Avoid blocking early milestones on later renderer features.

### 0. Conventions and minimal module

- Use GRAPE's toolchains: the latest GCC and Clang, and the latest C++ standard the project
  builds with. Confirm target hardware and workload examples; check the existing linalg FMA
  baseline (`x86-64-v3`, `armv8.2-a`) against them.
- Set up the experimental module using GRAPE's existing module/build conventions and write
  a concise design document with the contracts above.
- **Done when:** module builds with the project toolchains and its coordinate/ownership
  decisions are documented and testable.

### 1. Headless scene core

- Implement node lifecycle, hierarchy, local/world transforms, attachments, bounds and
  traversal; no SDL or Lua dependency. Start with brute-force queries; BVHs arrive in M6.
- Test basis-vector conventions and composition; deep/wide trees; dirty updates against full
  recomputation; stale/cross-scene handles; cycle rejection; reparenting; subtree deletion;
  empty, singular and non-finite cases.
- **Done when:** a headless C++ example constructs and modifies a hierarchy, and tests
  establish the invariants and error behavior above.

### 2. Rendering, views and interaction

Requirements: R4, R6–R11, R16, R17, R20, R22–R24.

- Extract a render snapshot per view; render opaque meshes, primitives and axes triads with
  directional lighting and a headlight using SDL GPU. Add several viewports bound to scene
  cameras and an examiner camera; reuse existing splat camera behavior where appropriate.
- Exercise resize, depth, resource lifetime and scene invalidation. Use offscreen render and
  readback for headless/software Vulkan image checks, plus an interactive example on target
  hardware.
- **Done when:** a two-view example (examiner plus a camera mounted on a moving link) displays
  a nested scene, selects an object correctly, and redraws after camera and scene changes.
  GPU resources and the core have clear ownership boundaries.

### 3. Annotations and live data

Requirements: R5, R13–R15, R18, R19, R35.

- Render text and image labels anchored to nodes, using SDL_ttf (already in `external/`) for
  glyph rasterisation. Add replaceable lines and point clouds, and the thread-safe update queue.
- Test label anchoring under moving parents and in multiple views, depth-tested versus
  always-on-top labels, per-frame buffer replacement, and updates submitted from another thread.
- **Done when:** an example animates a simple robot from a background thread, labels its
  frames, draws its path and shows a changing point cloud, at a measured update rate.

### 4. Scene loading

- Define and document the versioned Lua schema and implement transactional loading and
  resource path resolution. Add a representative scene file and C++ equivalent.
- Test malformed types and fields, unsupported versions, duplicate/missing IDs, invalid
  transforms, missing assets and diagnostics; compare the two constructed scenes.
- **Done when:** the example loads the file and produces the same evaluated scene as C++,
  and failures do not expose a partially built scene.

### 5. Splats and mixed rendering

- Integrate existing point/splat assets and sorting with shared device/frame ownership.
  Preserve the standalone splat viewer unless an intentional migration is agreed.
- Test point depth and Gaussian/opaque mesh occlusion, scene and camera invalidation,
  resize, sort-result publication and resource cleanup. Document visual approximations.
- **Done when:** a single interactive scene contains meshes, points and splats, and the
  documented opaque-depth behavior is demonstrated without a second device/window.

### 6. Collision and distance queries

Requirements: R29–R33.

- Implement collision shapes, per-asset and scene-level BVHs, cutoff distance and overlap
  queries, the allowed-pairs table and the voxel grid for live point clouds. Switch picking
  to the BVH.
- Test every narrow-phase pair against brute force and analytic cases (touching, separated,
  overlapping, degenerate shapes); BVH results against brute force over randomised scenes;
  refit after moves, reparent and deletion; a scene far from the origin; and that queries do
  not allocate.
- **Done when:** an example flies a sphere-and-capsule vehicle through a mesh and point-cloud
  environment, showing nearest distance and closest points as annotations, with query times
  measured.

### 7. Pose-source boundary and performance

- Implement a minimal fake physics adapter with a moving rigid body under a transformed
  parent; test mappings, removal, synchronization and invalid parent transforms.
- Stream named-node updates over `grape::ipc` to a remote viewer that loaded the same scene
  file (R36); test unknown names, dropped and reordered messages.
- Benchmark and profile the same release workloads on x86-64 and AArch64: static and
  changing deep/wide graphs, many shared instances, picking, collision and distance queries,
  and representative mixed scenes. Report hardware, compiler flags, data sizes, update rates, CPU/GPU timings,
  memory/allocations, frame-time percentiles and whether vsync is included.
- Record baseline and comparison methodology; set budgets with target hardware and user
  workloads before claiming a performance target. Compare incremental and full-update
  approaches and prioritize observed bottlenecks over presumed virtual-call costs.
- **Done when:** adapter behavior is demonstrable and benchmark results are reproducible
  enough to inform a specific next optimization.

## Decisions to revisit

- Exact public API, resource ownership and threading model.
- Scaling policy for physics parents.
- Name syntax: flat scene-unique names versus hierarchical paths (`robot/arm/tool`).
- Asset formats and stable external IDs; packaging of scene, loader and renderer modules.
- Whether a DAG/prototype system, animation, GPU-driven rendering or real
  physics integration earns its complexity based on examples and measurements.
- GPU backends and hardware performance budgets.

## Starting references

- *Design and Implementation of the Robotic Platform*, Journal of Intelligent and Robotic
  Systems 39(1):105–129, 2004. [Project archive and paper](https://cvilas.github.io/clemson-archive/projects/rp/index.htm).
- [GRAPE linalg design](../../common/linalg/docs/design.md)
- [GRAPE script](../../common/script/README.md)
- [GRAPE splat design](../../common/splat/docs/design.md)
- [Scratch scenegraph experiments](https://github.com/cvilas/scratch/tree/master/scenegraph/copilot)
- [SDL3 GPU API](https://wiki.libsdl.org/SDL3/CategoryGPU)
- Josie Wernecke, *The Inventor Mentor*, Addison-Wesley, 1994.
