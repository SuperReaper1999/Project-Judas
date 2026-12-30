# Build and diagnose the Vulkan backend

Use a Vulkan-enabled Linux build, a working loader and the required shader compiler resources. Request Vulkan and inspect the selected device in the log. Check resize and presentation independently of shader compilation. A successful OpenGL launch does not exercise this path.

## Build and run

Build on native Linux with a Vulkan 1.3 loader and driver, the Vulkan
development headers, glslang development files and SPIR-V Tools. Distribution
package names can vary. On Ubuntu the dependencies are `libvulkan-dev`,
`glslang-dev`, `glslang-tools` and `spirv-tools`. Ubuntu Resolute separates
the SPIR-V libraries into `spirv-tools-dev`. Install the Khronos validation
layers for validation runs.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DJUDAS_VULKAN=ON
cmake --build build --target judas judas_editor -j2
JUDAS_GRAPHICS=vulkan JUDAS_VULKAN_VALIDATION=1 \
  build/judas projects/renderer_v2_lab/renderer_v2_lab.judasproj
JUDAS_GRAPHICS=vulkan JUDAS_VULKAN_VALIDATION=1 \
  build/judas_editor projects/renderer_v2_lab/renderer_v2_lab.judasproj
```

OpenGL is the default runtime backend. A build configured with
`JUDAS_VULKAN=OFF` (the build default) rejects an explicit Vulkan request.
`AUTO` includes Vulkan if its dependencies are present. Use
`JUDAS_VULKAN_DEVICE` to require a particular device name substring.
A Vulkan validation request requires the Khronos layer and callback to
initialize successfully.

## Graphics lifetime and backend changes

Standalone Linux games can request a live backend switch through the
[settings API](judasjs/settings.md#backend-selection-and-recovery). The
restart preference is also available. The
`graphics-context-lifecycle` gate can retire one graphics host and create another
in the same process. When run with Vulkan selected in a dual-backend build,
it alternates OpenGL and Vulkan and checks that each retired host clears
its dispatch. That fixture has no running world.

| Owner | Lifetime and reconstruction |
| --- | --- |
| SDL window and graphics context | The standalone graphics rebuild replaces the native window and its OpenGL context or Vulkan surface. SDL, input settings, audio and jobs retain their existing owners. |
| Dispatch and device | Desktop GLAD is process-global. Context retirement clears its function pointers and capability flags, and every load starts with an empty table. The Vulkan bridge owns command buffers, fences, deferred resource destruction and the swapchain. Its shutdown waits for device work before destruction. |
| Renderer | Shaders, shadow charts, material bindings, transient arenas, font atlases and framebuffer storage belong to the device. A new renderer must recreate these resources before publishing a frame. Its shutdown currently runs before window teardown. |
| Asset manager | Graphics detachment retires the old handles and partial uploads. Decode jobs, demand and non-graphics assets stay in the existing manager. Renderer attachment queues previously resident graphics assets for restoration. |
| World and presentation | Cameras and local players can retire their render targets while retaining camera and player state. Terrain and deformables hold derived meshes. UI documents and scripts retain game state, but presentation references must be rebound and texture/font readiness rechecked. Weather and water render through the shared renderer. |
| GPU particle simulation | A process-local checkpoint transfers resident slots, free-list order, counters, birth IDs and pending impacts onto a replacement compute device. New collision geometry and view scratch are prepared by the normal code paths. |
| Editor | ImGui and detached viewport surfaces have additional graphics owners. They are outside the initial standalone transition. |

The `asset-residency` fixture exercises graphics replacement on an existing
asset-backed world. It checks resident meshes, script state, particle pools,
and the previous-backend recovery primitive after an injected renderer
initialization failure. The audio fixture independently checks live mixer
continuity. These are controlled native fixtures.

The standalone application services the request after it presents the current
frame. It pauses the world, captures resident particle state, retires graphics
owners and reconstructs the device. A zero-clock warmup restores active
camera targets and the HUD before gameplay resumes. The ordinary fixed-step
accumulator and application clock exclude the transition interval. The
`game-settings` fixture exercises the public switch, script and world
continuity, and the previous-backend recovery path.

## Detached editor windows

On Linux X11, including an SDL X11 session under XWayland, the Vulkan editor
can float a panel or a docked group in its own window. Drag the panel out of
the main editor to detach it, then drag it back to a docking target to
reattach. Scene and Game use the same world and renderer when detached.

This requires the instance extensions `VK_EXT_surface_maintenance1` and
`VK_KHR_get_surface_capabilities2`, and the device extension
`VK_EXT_swapchain_maintenance1` with `swapchainMaintenance1` enabled. The editor
selects single-window docking when those capabilities or SDL X11 are unavailable.
Native Wayland remains single-window. A failure to create or present an
individual secondary surface closes that panel and reports the failure.

The editor presents the main surface first. Each detached window has its own
swapchain and display target on the same graphics device and queue. Busy
secondary surfaces skip presentation. Resize retries after the previous
presentation fences signal. Close waits for that window's fences before
releasing the Vulkan surface and its SDL window. The runtime and the
single-window fallback retain their existing device requirements. Check [detachment](VULKAN_PARITY.md#editor-detachment-evidence) on the target desktop. The following comparison requires a matching device name and a fresh output directory.
```sh
python3 tools/vulkan/compare_backends.py --no-xvfb --device 'GTX 970' \
  --output build/vulkan-parity --frames 40 --shot 15 --shot 30 \
  projects/renderer_v2_lab/renderer_v2_lab.judasproj
```

The comparison reports the OpenGL repeatability control, Vulkan image
differences, exit status and validation messages. Read image differences
against the feature's rendering contract. An exit status of zero does not
guarantee exact equality.

## SDK and distribution

A Vulkan-enabled SDK stages to `build/linux-vulkan-sdk` through
`judas_linux_sdk`. Its Linux binaries link the system loader, `libvulkan.so.1`
(`libvulkan1` on Ubuntu). The default OpenGL backend requires an OpenGL
driver and the loader library. Installing a Vulkan driver is necessary only
for Vulkan selection. An explicit Vulkan request exits with the graphics
initialisation error if no compatible driver can start. The program does not
fall back to OpenGL.

Run `judas --build-info-json` and check `vulkan` to inspect a build's Vulkan
capability. For a running Vulkan application, the graphics startup log
identifies the device, driver and validation state. During an active Vulkan
session a device loss ends the process with an operation-specific diagnostic.
Restart the application to create a new device.
Treat `VK_ERROR_DEVICE_LOST` during device creation separately from a loss after startup. Creation retries are bounded. There is no supported mid-session device-loss recovery.

The linked glslang and SPIR-V Tools compiler translates engine shaders on the
target system. The SDK and exports made from it carry the compiler notices
and source versions in `third_party/vulkan` (under `engine` in exports).
Shader and Vulkan pipeline caches are generated per user and are excluded
from packages. On a Debian/Ubuntu build host using the installed distribution
compiler packages:

```sh
python3 tools/vulkan/debian_compiler_notices.py build/vulkan-notices
cmake -S . -B build -DJUDAS_VULKAN=ON \
  -DJUDAS_VULKAN_PACKAGE_METADATA="$PWD/build/vulkan-notices"
cmake --build build --target judas_linux_sdk -j2
python3 tools/package_sdk.py verify build/linux-vulkan-sdk
```

For a different compiler distribution, supply a metadata directory containing
`PROVENANCE.json` with schema 1 and `components.glslang` and
`components.spirv-tools`. Each entry names the linked source, version and
relative `licence` file. Include the referenced licence texts.
Distribution qualification uses the Ubuntu 24.04 build and verifies every
public tool against the glibc 2.39 ceiling. SDKs built on other hosts may
require newer system libraries. Windows, Android and Web Vulkan are outside
this integration.

## Mesh pipeline preparation on Linux

For a player startup scene with mesh components the Vulkan bridge uses
the stock mesh VAO to prepare two common triangle pipelines while assets
load. It predicts the scene colour format, the general mesh layout and
the solid instanced layout. Workers compile from snapshots. The render
thread alone publishes results, and only an exact pipeline key match can
consume a job. Other layouts, unavailable threads and failed speculation
retain on-demand creation. Shader retirement and device shutdown join
outstanding work before releasing the corresponding Vulkan objects.
The driver pipeline cache remains internally synchronized.

Use JUDAS_VULKAN_TRACE=1 to match each warm hit to its pipeline program
generation and vertex layout. Worker timings overlap each other and
resource loading. Compare process launch through the first frame with
fresh graphics caches and identical script caches, rather than adding
pipeline times. The normal desktop player draws during splash loading.
JUDAS_TEST_SCRIPT uses blocking resources and bypasses that splash.

The loading barrier prepares already resident static mesh maps even when
visual streaming is enabled. Cooked demand-loaded meshes are skipped.
A previous discovery draw may have prepared just one displacement level.
Fill the missing levels under the existing relief budget before gameplay.

For a traced player scene drawing both standard mesh layouts, run
`python3 tests/check_vulkan_mesh_warmup.py path/to/stderr.log` after
shutdown. The check requires both layouts to be consumed and compiled
before their hit records. A scene using just one layout is unsuitable for
this check. Measure latency separately because a hit can wait for a job.

### Uncapped primary presentation

For windowed measurements, record both the render size and the native surface
size. A desktop can constrain a requested 1920×1080 window to a smaller area.
If SDL still reports the requested size, Judas checks the current Vulkan
surface limits before rebuilding the primary or detached swapchain. An unchanged
effective extent avoids a device idle wait and rebuild on every frame. Resize,
out-of-date and suboptimal handling still apply. Use `JUDAS_VULKAN_TRACE=1`
to check the actual swapchain dimensions and recreation count.

On the primary IMMEDIATE surface Judas requests five swapchain images, clamped
to surface limits. This leaves spare images during scanout without changing the
two-frame submission throttle. FIFO, mailbox and auxiliary surfaces keep their
previous policy. Check actual counts with `JUDAS_VULKAN_TRACE=1`. Two extra
RGBA8 images cost about 15.8 MiB at 1080p before driver padding.
