# Judas Engine Alpha v2.2.0

`2.2.0-alpha.1` follows [Judas Engine Alpha v2.1.0](ALPHA_V2_1_0_NOTES.md).
The official SDK target remains Linux x86-64 on Ubuntu 24.04 and newer.
OpenGL is the default renderer and Vulkan is available on Linux. See the
[support matrix](ALPHA_SUPPORT_MATRIX.md) for platform and rendering limits.

## Scripts and editor

- Keep writing JudasJS. [Editor Play and Export](judasjs/compiled-projects.md)
  compile the registered project to C++. Linux tools and games, Android games
  and browser exports no longer use QuickJS. Unsupported code stops the build
  with a source diagnostic. Play reuses unchanged modules. Standalone games
  carry their own compiled scripts.
- [Live Inspector](EDITOR_GUIDE.md#tune-a-running-script) edits exposed fields
  on a selected running instance without restarting it. Use **Play & tune**
  or press **Shift+F1** during Play. Choose an object in the Inspector or
  click it in **Scene**. Apply once, drag a number or lock a value for the
  session. Stop discards temporary changes. **Copy selected to scene** creates
  one undoable edit using the actual values after gameplay updates.
- [Source debugging](SCRIPT_DEBUGGING.md) supports breakpoints, stepping,
  local inspection and deliberate reload. Linux authors can prepare
  [trusted scripted replacements](MODDING.md) for an already exported game.
- Eligible Linux fixed updates can use workers for independent numeric
  loops and maps. Cost sampling includes input preparation and ordered results.
  Guarded batches cover entity position reads and uniform character velocity
  changes. Dependent work stays serial. See [multicore scripting](judasjs/compiled-projects.md#experimental-multicore-scripting).

## Rendering, physics and saves

- Rigid meshes can use a [simpler shadow mesh](RUNTIME_RENDERING.md#optional-rigid-shadow-meshes)
  or stop casting while staying visible and receiving shadows. Existing meshes
  keep their previous defaults. Desktop changes also cover soft shadow sampling,
  opaque shading, Vulkan mesh residency and first-use particle pipelines.
- The [profiler](PROFILER.md) can capture the first frame over a chosen budget
  with the surrounding frame history. See [Carnage replays](CARNAGE_PERFORMANCE.md)
  for measured workloads and unresolved timing limits.
- New physical checkpoints carry versioned contact history and solver order
  for moving bodies. Older checkpoints without that history retain their
  original cold-start behaviour. Existing [save compatibility rules](SAVE_EVOLUTION.md)
  still apply. The engine cannot reconstruct missing script state.
- Releasing bodies avoids repeated entity-index construction. Collision
  detection limits invalidation of cached work to relevant bodies.
- The native rigid-motion solver reuses the initial inertia and momentum
  preparation across the full- and half-interval rotation probes. Each probe
  still solves and checks convergence at its own duration.
- Deformable contact projection reuses conservative child bounds within a
  frozen material substep. A per-body velocity observation is refreshed
  after each reaction, preserving projection and contact order.
- Wheel tread probes share a broadphase traversal and prepared collider geometry.
  Each probe keeps its own eligibility, nearest hit and tie order. Native
  crush trials also reuse the frozen chassis inertia during support impulses.
- The Linux Alpha SDK includes the experimental single-chassis Challenger
  material response. Ordinary projects retain rigid response. The private
  [Crash Yard fixture](CHALLENGER_CRUMPLING_CHECKPOINT.md) opts in at
  launch and demonstrates same-impact crush, a rigid comparison and rollback.
  Its car, scene and scripts are outside the distributed archives. The native
  release gate requires the authored sled replay to yield and validates
  rigid rollback using the same engine build as the packaged runtime.

## Building and upgrading

Use the complete Linux SDK in a new directory and edit writable project copies.
Authoring needs Python 3.11+, Node.js, a C++ compiler, binutils and the system
development libraries described in the [SDK guide](judasjs/compiled-projects.md#full-linux-sdk).
Standalone games run without the authoring toolchain. Re-export existing games
to pick up the new runtime. Back up saves before testing upgrades.

[Android](ANDROID.md) and [WebAssembly](BROWSER_SUPPORT.md) remain optional
game targets with their own toolchains. Android changes include resource-overlay
handling and clipping fixes for SwiftShader. The tracked source archive includes
the qualification documents used by Linux SDK staging.

## Known limits

- JudasJS does not support dynamic code evaluation, top-level await or saving
  suspended activations. Test the actual project and save route before shipping.
  Success on one browser, emulator or phone does not certify other devices.
- The Challenger development checkpoint passed 11 of 12 exact-build native
  timing pairs. The OpenGL 720p peak limit remains open, including a miss in
  the focused follow-up. All six 1080p pairs and every p95 check passed.
  These are private fixture measurements, separate from hosted SDK CI.
- The Vulkan XWayland pacing limitation and the OpenGL Millbrook opening
  hitch described in the [v2.1.0 notes](ALPHA_V2_1_0_NOTES.md) remain open.
