# Compare a scene on both graphics backends

Use the same saved camera, settings and drawable extent. Capture a settled frame and a frame after motion. Check capability fallbacks before comparing image differences. Use native hardware for performance comparisons.

OpenGL is the default. Use `JUDAS_GRAPHICS=vulkan` on a Vulkan-enabled Linux
build to select Vulkan. See the [setup and SDK requirements](VULKAN_INTEGRATION.md).
Vulkan normally uses the bridge. Only set `JUDAS_VULKAN_NATIVE_MESH=1` when investigating the alternative mesh pass. Check the active path before comparing draw counts.

## What the backends share

`EngineHost` and `Window` select the device and install graphics entry points.
The scene, animation, camera, Lucifer, terrain, particles, water and UI owners
submit to the same renderer on both backends. OpenGL resolves the entry points
from its driver. Vulkan supplies the engine's OpenGL-shaped dispatch functions
and records native Vulkan commands. `VkShader.cpp` compiles the shared GLSL to
SPIR-V, `VkDraw.cpp` owns pipeline state and bindings, `VkTexture.cpp` owns image
operations, and `VkCore.cpp` owns queues, image synchronization, resource
retirement and swapchain presentation. Vulkan uses an offscreen default target
and blits it to the swapchain with the required orientation. Physics, save formats,
navigation, JudasJS gameplay and game-side contracts stay shared.

## Capability matrix

| Area | What to compare | Limits |
|---|---|---|
| Opaque and cutout geometry | Fix the camera, material and visible population. Check depth edges and missing triangles. | Pipelines, resource barriers and driver compilation differ. Record cold and warm passes separately. |
| Lighting and shadows | Move a blocker under a fixed lamp and compare the receiver. Inspect selected slots and chart redraws. | Cached depth still incurs receiver shading. |
| Terrain and water | Cross an LOD boundary and inspect a moving waterline. Compare physics quantities separately. | Edge coverage can differ between rasterizers. The fluid grid belongs to simulation. |
| Particles | Verify the selected backend, births and active count. | Compute needs device support. Check [fallback policy](PARTICLES_V2.md) before comparing effects. |
| Animation and cameras | Check pose, visibility and a secondary target at the same tick. | A camera feed is a separate pass. Do not infer a second simulation step. |
| UI, text and maps | Compare glyphs and layout after resizing. | Use the same font assets, locale and drawable extent. |
| Editor windows | Detach, resize and redock each view. | Vulkan requires [present fences](VULKAN_INTEGRATION.md#detached-editor-windows) for detachment. |

Use [the comparison command](VULKAN_INTEGRATION.md) for a matching build. Repeat the same backend first to identify nondeterministic frames. Check scene contents, telemetry and edge differences alongside the image score. Test device recreation separately from ordinary resizing. Android and browser targets use separate graphics paths.

## Editor detachment evidence

Detach Scene and Game independently, resize, redock and close each view. Check input focus and rendering after each operation. Native Wayland uses single-window docking. See [surface lifetime](VULKAN_INTEGRATION.md).
