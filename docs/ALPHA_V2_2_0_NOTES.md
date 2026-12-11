# Judas Engine Alpha v2.2.0

`2.2.0-alpha.1` follows [Judas Engine Alpha v2.1.0](ALPHA_V2_1_0_NOTES.md).
The official SDK target remains Linux x86-64 on Ubuntu 24.04 and newer.
OpenGL is the default renderer and Vulkan is available on Linux. See the
[support matrix](ALPHA_SUPPORT_MATRIX.md) for platform and rendering limits.

## Changes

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

- The tracked source archive includes the three qualification documents
  used by Linux SDK staging.

## Known limits

- The Challenger development checkpoint passed 11 of 12 exact-build native
  timing pairs. The OpenGL 720p peak limit remains open, including a miss in
  the focused follow-up. All six 1080p pairs and every p95 check passed.
  These are private fixture measurements, separate from hosted SDK CI.
- The Vulkan XWayland pacing limitation and the OpenGL Millbrook opening
  hitch described in the [v2.1.0 notes](ALPHA_V2_1_0_NOTES.md) remain open.
