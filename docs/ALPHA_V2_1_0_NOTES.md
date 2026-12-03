# Judas Engine Alpha v2.1.0

`2.1.0-alpha.1` is a performance-focused Alpha update to
[`2.0.0-alpha.1`](ALPHA_V2_0_0_NOTES.md). The official SDK target remains
Linux x86-64 on Ubuntu 24.04 and newer, with OpenGL as the default and
[Vulkan available](VULKAN_INTEGRATION.md). See the
[support matrix](ALPHA_SUPPORT_MATRIX.md) for platform boundaries.

## Changes since the published Alpha

- JudasJS reuses the ordered script schedule across callback phases and
  avoids repeated entity and body resolution in transform access.
- UtilityAI reuses immutable definitions in script snapshots and avoids
  deep copies during evaluation. The [AI architecture guide](GAME_AI.md)
  describes scheduling and the division between engine and game responsibilities.
- Independent animation palette preparation can use a bounded worker lane.
- Advanced Water reuses per-cell transport limits. Explicit idle-region
  suspension includes body-aware wakeups. See [Advanced Fluids V2](ADVANCED_FLUIDS_V2.md).
- The renderer reuses visibility and streaming mesh preparation across passes.
  Unchanged Terrain V2 can reuse exact directional shadow maps when the
  projection and relevant casters agree. Submission changes retain the
  coplanar ordering contract for opaque and alpha-masked geometry.
- Character collision queries avoid redundant work while retaining the
  existing movement and collision contracts.

## Known limits and deferred work

- On KDE Wayland with the GTX 970 and NVIDIA 580.196.07, standalone Vulkan
  through XWayland can exhibit approximately 10 ms pacing intervals at
  full-output 1080p even with IMMEDIATE presentation. The native Wayland
  preference prototype is outside this release. A deferred initial swapchain
  failure can escape fallback and abort in that prototype. A real Xorg
  session and a second real Wayland compositor and driver stack remain
  required qualification for that change.
- A separate opening hitch has been observed in the OpenGL Millbrook replay.
  Steady-state frame timing and startup latency are evaluated separately.
- Performance varies with the game, graphics configuration and platform.
  The controlled benchmark captures establish results for their recorded
  workloads. See the [performance guide](WHOLE_ENGINE_PERFORMANCE.md).
