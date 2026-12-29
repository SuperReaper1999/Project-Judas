# Linux Vulkan backend

The integration uses the current engine renderer and shaders. When Vulkan is
selected, the Vulkan bridge fills the graphics dispatch table and owns device
resources, command recording and presentation. This keeps material overrides,
structural skinning, shadow policy and camera preparation with the current
renderer. The historical explicit mesh and shadow pass is preserved behind
`JUDAS_VULKAN_NATIVE_MESH=1` for migration work. It predates structural
skinning and current shadow and material submission optimizations. Use the
bridge for integration testing.

The Vulkan bridge uses transient uploads by default. Busy ranges are replaced and
retired after their Vulkan submission completes, which avoids waiting on
persistent OpenGL stream pages during draw submission. Static draw buffers
prefer mapped device-local memory when available. Static and GPU-owned
storage now use separate 8 MiB pools to avoid reserving a 32 MiB mapped
block for small feedback buffers. Host staging keeps its 32 MiB pages.
Pooled static requests stay within half the eligible heap. Requests over
8 MiB use dedicated blocks. If a new static page cannot fit, a request
of at least 1 MiB gets one exact-sized dedicated allocation attempt.
A dedicated request may cross the halfway mark only if
total mapped device-local buffer allocations then fit within half the heap
plus the smaller of 32 MiB and one eighth of the heap. Requests that exceed
the budget or fail allocation fall back to host memory.
`JUDAS_VULKAN_TRACE=1` reports peak mapped static-buffer usage
at shutdown.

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
single-window fallback retain their existing device requirements. The
[parity record](VULKAN_PARITY.md#editor-detachment-evidence) gives the exact
automated and human test scope.

On the GTX 970 under isolated Openbox/Xvfb, the editor viewport fixture
alternated one docked and one floating Game panel with pixel readback and
validation disabled during timing. The six 120-frame samples per mode gave
median run p50/p95/p99 of 18.17/18.37/18.56 ms docked and
20.86/21.11/21.53 ms floating. The floating variant issued one extra
submission and present per frame. This includes Xvfb presentation and costs
from the shared editor fixture. It does not measure KWin or physical scanout.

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
The GTX 970 with NVIDIA 580.178.04 intermittently returned
`VK_ERROR_DEVICE_LOST` during device creation in local trials. The bounded
startup retry recovered and the affected programs completed. The cause on
this host is unresolved. Device-loss recovery during an active session is
outside the supported lifecycle.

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

## Parity and qualification

See the [backend parity assessment](VULKAN_PARITY.md) for tested contracts,
known differences, and reproduction commands. Linux CI exercises Vulkan with
Mesa llvmpipe on Ubuntu 24.04 and qualifies relocated OpenGL and Vulkan exports.
Software-driver evidence covers functional behaviour. GPU performance and
human editor acceptance require separate evidence.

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

### Moor End startup and streaming evidence

GTX 970, driver 580.196.07, Linux Vulkan player, fresh graphics caches,
same native script cache inputs, modern profile and shadows enabled.
In a disposable mixed project eight wall meshes were cooked with
`judas_cook` and kept their original asset IDs. Source meshes remained
pinned. The 1024 MiB streaming setting deliberately undersized this
project. Its pinned resources alone exceed the limit. The 3584 MiB
desktop check fit with zero reported excess in the retained frames.

The 1080p offscreen scripted player uses blocking resource loads.
Launch to first harness present fell from 18.44 to 17.08 s for the
resident project and 18.34 to 17.04 s for mixed. Frame zero fell from
1688 to 233 ms and 1709 to 236 ms respectively. Across frames 1–309
excluding seven screenshot readbacks, p50 / p95 / p99 / max in ms:

| 1080p player | Before | After |
| --- | --- | --- |
| Resident | 6.52 / 8.44 / 8.62 / 8.69 | 5.09 / 5.72 / 6.39 / 6.60 |
| Mixed | 6.51 / 10.01 / 27.12 / 79.05 | 5.20 / 5.88 / 6.23 / 9.12 |

All seven resident RGB captures matched. The mixed runs differed by up
to four draws at the sampled events. Six images matched and the seventh
had differences within a 17 × 7 px region. No simulation steps were
discarded. Interval zero, uncapped. Peak mixed process RSS 1,632,636 KiB.

The desktop player used asynchronous resources, the same camera sequence,
shadows enabled, render scale 1, VSync off and no cap. The script logged
settings and quit after the route. The profiler retains the final 119
gameplay frames plus shutdown. These percentiles exclude shutdown and
do not cover the entire route. The desktop reduced a windowed request to
1920×998, so both 1080p samples below used verified borderless 1920×1080.

| Desktop player | Startup s | p50 / p95 / p99 / max ms |
| --- | ---: | --- |
| 1080p before | 17.65 | 19.89 / 29.90 / 30.56 / 32.33 |
| 1080p after | 16.56 | 5.15 / 9.75 / 10.00 / 10.04 |
| 720p after | 16.45 | 3.81 / 4.83 / 5.04 / 5.21 |

Both borderless captures submitted a median 2,084,615 triangles.
Median aggregate shadow GPU time fell from 14.31 to 2.02 ms. In the
windowed investigation, changing only the loading policy to blocking
also reduced shadow time but delayed launch. A trace showed four spilled
vertex buffers including 4,548,432 bytes used by an 11-instance draw.
Relaxing pooled eligibility alone did not help. Smaller GPU-owned pools
and exact-sized retries kept those buffers local with asynchronous loading.
Peak mapped static allocation rose from 119.96 to 130.80 MiB, under the
existing dedicated limit. Small allocations can still fall back to host
memory. Borderless peak RSS was 3,134,028 KiB. This test covers the route
through a mixed scene, not sustained churn across an open world.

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

Moor End relief gameplay on GTX 970 (580.196.07, X11, 99.90 Hz), VSync off,
uncapped, shadows on. Last 119 standalone frames per launch, excluding startup
(16.4–17.1 s), no discarded simulation time. Milliseconds below.

| view / images | p50 | p95 | p99 | max | >8.33 ms |
|---|---:|---:|---:|---:|---:|
| 1080p borderless bff65a6d | 5.15 | 9.75 | 10.00 | 10.04 | 11 |
| 1080p 3 traced | 5.05 | 8.37 | 10.01 | 10.03 | 6 |
| 1080p 4 traced | 4.84 | 6.06 | 7.83 | 8.59 | 1 |
| 1080p 5 | 4.72 | 5.74 | 5.95 | 6.04 | 0 |
| 1080p 5 repeat | 4.98 | 5.69 | 5.95 | 6.05 | 0 |
| 720p windowed bff65a6d | 3.81 | 4.83 | 5.04 | 5.21 | 0 |
| 720p windowed 5 | 3.85 | 5.04 | 5.39 | 5.47 | 0 |

Three-image tracing showed 6.46 ms inside acquire. Median submitted triangles
were 2.085M for both the baseline and five-image repeat. These are game frame
times, not scanout latency. The windowed run showed no improvement.
