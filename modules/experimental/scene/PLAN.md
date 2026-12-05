# Scenegraph: design and implementation plan

Status: proposal, not an implemented API. Intended module: `modules/experimental/scene`.

## Purpose

Build a modern C++ scenegraph for authoring, inspecting and visualising 3D scenes in GRAPE.
This is an educational project: make the trade-offs and measurements visible, not just the
result. Draw on Open Inventor's compositional model, actions, picking and examiner interaction,
without reproducing its implementation or requiring file/API compatibility.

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
animation/behaviour scripting, an editor, asset streaming, distributed scene replication,
general-purpose physics, or exact compositing of all transparent surfaces. Add features when
an example motivates them.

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
- Give nodes optional names; do not rely on names for uniqueness or identity. File references
  use explicit IDs, checked for duplicates and dangling references.
- Define deletion explicitly: initially remove the entire subtree and invalidate its handles;
  resources outlive attachments according to their own ownership policy.
- Reparenting defaults to preserving the local transform. Provide a separate preserve-world
  operation only with a defined failure for a non-invertible parent. A failed operation
  must not leave the hierarchy partially modified.
- A scene can hold visual, camera and light attachments without creating a class for every
  node type. Material overrides, if added, must be scoped and explicit rather than inherited
  through order-dependent traversal state.

### Geometry and coordinate conventions

- Document handedness, world up, camera forward/up, units, angle units, vector and matrix
  multiplication order, quaternion component order and composition. Use SI units at public
  interfaces. Define clip-space and depth conventions at the renderer boundary.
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
- Start with a documented numeric precision. Consider double world coordinates and
  camera-relative float GPU data only when a representative large-world example requires
  them. Test conversions and precision before claiming large-world support.

### Updates, concurrency and errors

- Initially use a single writer and an explicit update/extraction boundary. No concurrent
  mutation during traversal; immutable snapshots may be consumed separately after extraction.
  Specify snapshot/resource lifetime and GPU frames-in-flight ownership when implementing it.
- Dirty local transforms propagate to dependent descendants; resource and local-bound changes
  invalidate affected world bounds. Correctness comes first: compare incremental results
  against a full recomputation, including reparent and deletion.
- Choose and document error conventions consistent with GRAPE: invalid handles, invalid
  schema and unsupported operations must fail explicitly, without partial scene mutation.
  Diagnostics for files should include file and logical field path.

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

## Milestones and acceptance criteria

Each milestone should include an example, focused tests and a short explanation of decisions
and limitations. Avoid blocking early milestones on later renderer features.

### 0. Conventions and minimal module

- Confirm target hardware, compiler/toolchain and workload examples; check the existing linalg
  FMA baseline (`x86-64-v3`, `armv8.2-a`) against them.
- Set up the experimental module using GRAPE's existing module/build conventions and write
  a concise design document with the contracts above. Explore C++26 features where supported;
  gate compiler/library-specific facilities rather than assuming `-std=c++26` implies all
  C++26 features are available.
- **Done when:** module builds with supported project toolchains and its coordinate/ownership
  decisions are documented and testable.

### 1. Headless scene core

- Implement node lifecycle, hierarchy, local/world transforms, attachments, bounds and
  traversal; no SDL or Lua dependency. Start with brute-force queries.
- Test basis-vector conventions and composition; deep/wide trees; dirty updates against full
  recomputation; stale/cross-scene handles; cycle rejection; reparenting; subtree deletion;
  empty, singular and non-finite cases.
- **Done when:** a headless C++ example constructs and modifies a hierarchy, and tests
  establish the invariants and error behavior above.

### 2. Minimal rendering and interaction

- Extract a render snapshot; render a few opaque meshes and a camera using SDL GPU. Add
  picking and examiner navigation; reuse existing splat camera behavior where appropriate.
- Exercise resize, depth, resource lifetime and scene invalidation. Support headless/software
  Vulkan checks where practical, plus an interactive example on target hardware.
- **Done when:** the example displays a nested scene, selects an object correctly, and redraws
  after camera and scene changes. GPU resources and the core have clear ownership boundaries.

### 3. Scene loading

- Define and document the versioned Lua schema and implement transactional loading and
  resource path resolution. Add a representative scene file and C++ equivalent.
- Test malformed types and fields, unsupported versions, duplicate/missing IDs, invalid
  transforms, missing assets and diagnostics; compare the two constructed scenes.
- **Done when:** the example loads the file and produces the same evaluated scene as C++,
  and failures do not expose a partially built scene.

### 4. Points, splats and mixed rendering

- Integrate existing point/splat assets and sorting with shared device/frame ownership.
  Preserve the standalone splat viewer unless an intentional migration is agreed.
- Test point depth and Gaussian/opaque mesh occlusion, scene and camera invalidation,
  resize, sort-result publication and resource cleanup. Document visual approximations.
- **Done when:** a single interactive scene contains meshes, points and splats, and the
  documented opaque-depth behavior is demonstrated without a second device/window.

### 5. Physics boundary and performance

- Implement a minimal fake physics adapter with a moving rigid body under a transformed
  parent; test mappings, removal, synchronization and invalid parent transforms.
- Benchmark and profile the same release workloads on x86-64 and AArch64: static and
  changing deep/wide graphs, many shared instances, picking, and representative mixed
  scenes. Report hardware, compiler flags, data sizes, update rates, CPU/GPU timings,
  memory/allocations, frame-time percentiles and whether vsync is included.
- Record baseline and comparison methodology; set budgets with target hardware and user
  workloads before claiming a performance target. Compare incremental and full-update
  approaches and prioritize observed bottlenecks over presumed virtual-call costs.
- **Done when:** adapter behavior is demonstrable and benchmark results are reproducible
  enough to inform a specific next optimization.

## Decisions to revisit

- Exact public API, error mechanism, resource ownership and threading model.
- World-up/handedness defaults, initial precision, scaling policy for physics parents.
- Asset formats and stable external IDs; packaging of scene, loader and renderer modules.
- Whether a DAG/prototype system, animation, spatial index, GPU-driven rendering or real
  physics integration earns its complexity based on examples and measurements.
- Target compiler matrix, C++26 feature gates, GPU backends and hardware performance budgets.

## Starting references

- [GRAPE linalg design](../../common/linalg/docs/design.md)
- [GRAPE script](../../common/script/README.md)
- [GRAPE splat design](../../common/splat/docs/design.md)
- [Scratch scenegraph experiments](https://github.com/cvilas/scratch/tree/master/scenegraph/copilot)
- [SDL3 GPU API](https://wiki.libsdl.org/SDL3/CategoryGPU)
- Josie Wernecke, *The Inventor Mentor*, Addison-Wesley, 1994.
