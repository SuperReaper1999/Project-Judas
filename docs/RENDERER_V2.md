# Rendering architecture and graphics policy

Judas shares one renderer across engine, editor and native SDK applications.
OpenGL is the default backend. On qualified Linux builds with Vulkan enabled,
`JUDAS_GRAPHICS=vulkan` selects native Vulkan execution through Judas's GLAD
dispatch bridge. The shared renderer still submits through the same graphics
interface. The historical explicit Vulkan mesh and shadow path requires
`JUDAS_VULKAN_NATIVE_MESH=1` and remains experimental. See
[Linux Vulkan integration](VULKAN_INTEGRATION.md) for setup and support scope.

Desktop capability selection and GLES/WebGL adaptation use the same rendering
architecture. [Lighting and shadows](LUCIFER_V2.md),
[runtime appearance](RUNTIME_RENDERING.md), [materials](MATERIALS.md),
[cameras](CAMERA_TARGETS.md), [particles](PARTICLES_V2.md) and
[terrain](TERRAIN_V2.md) describe practical feature use.

## Ownership

| Owner | Responsibility |
| --- | --- |
| `EngineHost` / `Window` | Graphics context and context-thread lifetime |
| `Renderer` | Public coordination, handles, passes and statistics |
| `GraphicsCapabilities` | Actual context/entry-point/limit negotiation and selected profile |
| `ShaderLibrary` | Canonical sources, profile adaptation and named shader failures |
| `SubmissionQueue` | Typed compatibility groups and ordered transparent submission |
| `GeometryPages` | Shared immutable vertex and index ranges for small, plain meshes |
| `StreamArena` | Context-owned bounded upload pages, completion and portable orphaning |
| `ViewUniforms` | Explicit camera/pass uniform transport and binding recovery |
| `ShadowPassCache` / `ShadowSystem` | Exact relevant caster keys, chart allocation, invalidation and same-frame consumption |
| `RenderTargets` | Target handles and scoped framebuffer/camera/HDR continuation |
| `ComputeDevice` | Optional bounded native storage/kernel dispatch and explicit barriers |
| `ParticlePass` | Presentation of existing particle simulation results |

Resources prepare CPU data on workers and publish GPU objects on the context
thread. Destroying a handle releases its owned resources; leased geometry stays
alive until the final owner retires it. Mutation of immutable shared geometry is
rejected. Per-instance materials, palettes and structural ownership remain distinct.

## Submission and visibility

Opaque geometry groups only when actual resources/material state are compatible.
Sorted-alpha sprites merge only consecutive compatible work; a later compatible
sprite cannot cross an intervening draw. Cameras and shadow passes use their own
frusta. Unknown/invalid bounds fail open; culling never disables physics, scripts,
audio, residency or simulation. UI/debug lines are separate from mesh culling.

The static visibility index keeps the pose, render layer and entity
visibility used to build each eligible bound. Component visibility and
region publication are checked on traversal. Changing entity visibility
updates the indexed entry. Moving an object returns it to ordinary
sampling. Origin or mesh bounds changes require fresh bounds. A mesh
slot is only a lookup hint. The resource manager checks the full asset
ID and readiness before returning the current handle and counting use.

With visual streaming enabled, the asset request pass supplies the pose
of each ordinary static mesh to the shadow and camera passes for that
presentation. The next presentation samples the pose again. Views keep
their own frustum and layer checks. See the [per-object measurements](VISIBLE_OBJECTS_23.md)
for the two paths, shadow checks and gameplay results.

The shared modern mesh renderer links a second colour program without fragment
rejection. It uses the same lighting, view, weather and material inputs. An
opaque collection draw can use it only when every primitive is opaque, every
base factor and instance tint has unit alpha, and no hair shading is active.
Mixed foliage, cutouts, sorted blends, terrain transitions, water and shadow
passes keep their existing programs. Portable profiles and a failed optional
link use the general program.

The modern dense opaque prepass still requires at least two batches, 256
cheap instances (at most 1,024 triangles per source mesh) and compatible
depth and colour state. Repeated cheap batches keep their depth draw. For a
single instance, Judas skips that extra draw only when a conservative estimate
of the projected bounds covers less than 16,384 pixels in the current viewport.
Unknown bounds and bounds crossing the eye keep the draw. Each colour draw
still runs in its original order. A new viewport can change the prepass count
even when the meshes and LOD choices stay the same.

### Distant mesh submission

On the modern desktop path, Judas can submit adjacent opaque singletons in
one indexed multi-draw. The camera still tests each object and selects its
detail separately. Each command uses the original indices, transform and tint
in queue order. A repeated mesh retains its instanced batch. The depth prepass
and shadow charts still choose and submit their own objects.

On modern OpenGL, a shadow chart can group four or more adjacent visible
singletons on one shared geometry page. Each command retains its own index
range, base vertex and transform. A light can see an object outside the
camera, so camera distance and screen size do not filter this pass.
The group requires matching winding, opaque untextured geometry and no
material bindings. Short runs retain individual model uniforms. Setting
`JUDAS_DISTANT_GROUPS=0` disables the shared pages for both passes.
The camera's distant-group counters exclude shadow calls. Compare
`shadowDraws` and `shadowTriangles` separately.

Within each of those depth-only passes, modern OpenGL can combine adjacent
instanced draws of the same rigid mesh across different opaque materials.
The mesh must have no primitive ranges or LOD chain. The batches need the
same winding and effective culling, one valid material binding each and
no displacement. This repeated-mesh path excludes masked surfaces, ordered draws and singletons.
The renderer copies transforms and tints in submission order into reusable
scratch space, limiting each combined upload to one stream page. Vulkan retains its normal submission path.

For colour, the modern OpenGL solid shader can combine adjacent repeated
PBR batches that differ only in base colour, roughness and metallic factors.
It reads those factors from two extra instance attributes on combined draws.
The original tint and transforms are unchanged. The renderer compares the
resolved texture handles, sampling and UV settings, sidedness, emission and
normal and occlusion strengths. It leaves overrides, hair, relief, fades,
generated textures, meshes with primitive ranges or LOD chains and ordered
draws separate. Disabling the solid shader also disables this optimisation.
The wider stream uses the same per-upload page limit as depth grouping.

* Small, rigid indexed meshes share an append-only GPU buffer and VAO at upload.
  A mesh needs one complete triangle range, no embedded materials, skin or LOD
  chain, at most 1,024 triangles and at most 64 KiB of vertices and indices.
  Pages grow from 64 KiB to 2 MiB. Allocation falls back to private buffers if
  opening another page would take unused space over 8 MiB. The last owner frees
  a page. Editing vertices gives that mesh a private vertex stream and VAO.
  Its immutable indices stay in the original page.
* The perspective camera can group consecutive draws from the same page when
  the projected bound is below 16,384 pixels and its nearest point is beyond
  32 times the near clip distance. These are conservative selection heuristics.
  A texture or generation change, winding change, material binding, fade,
  repeated instance batch or incompatible geometry ends the run.
* At most 256 commands use one upload of instance attributes and indexed
  commands. Vulkan also respects the device's draw limit and requires both
  [multiple indirect draws](https://docs.vulkan.org/refpages/latest/refpages/source/vkCmdDrawIndexedIndirect.html)
  and [indirect first-instance support](https://docs.vulkan.org/refpages/latest/refpages/source/VkDrawIndexedIndirectCommand.html).
  The portable profiles and the separate experimental native Vulkan mesh
  pass use the existing individual buffers and draws.

Set `JUDAS_DISTANT_GROUPS=0` before launch to disable both geometry pages and
multi-draw. The queue's exact-key shortcut for draws without material slots
operates independently. Compare `Geometry page bytes` and `Geometry payload
bytes` in the profiler to see reserved space and the live ranges it holds.

Run `tools/benchmarks/prepare_distant_groups.py --out .cache/freight` via the
[workspace guard](WORKSPACE_STORAGE.md) to create a standalone test project.
Launch `Freight.judasproj` with its `720.txt` or `1080.txt` as
[`JUDAS_TEST_SCRIPT`](TEST_HARNESS.md) at the matching 16:9 size. The route
travels between stacks, rises above them, then looks across the terminal.
See [the desktop measurements](DISTANT_GROUPS_23.md) for the two
resolutions, nearby-object and shadow checks, memory use and cases
where the renderer kept individual draws.

Skin matrices and local bounds are shared for identical immutable pose inputs in
one frame. The bounds cache is bounded to 256 owners / 4 MiB and clears at frame
and shutdown boundaries. It is not a persistent approximate-pose cache.

Desktop OpenGL also shares uploaded skin palettes across shadow and colour
draws. Each frame starts with an empty index. The key is the complete matrix
byte sequence, including its length, so an in-place animation change cannot
reuse stale bones. Two characters can share a palette without sharing their
model transforms. The renderer keeps at most 256 buffer/texture pairs for
palettes of up to 256 joints each (4 MiB of matrix payload per side at
64 bytes per matrix, excluding driver renaming and allocator overhead).
Larger palettes and overflow still stream through the ordinary draw path.
Shutdown deletes the GL objects. Vulkan, Web and Android retain their own
upload paths. In a profile, compare `Pose upload bytes` and `Pose upload reuses`
for cached draws with `Pose palette upload` time and whole-frame intervals.

Compatible opaque mesh parts can submit one contiguous shadow draw. Eligibility
requires complete contiguous triangles, identical face-culling/winding and opaque
materials, with safe draw counts. Hidden parts and structural sections retain
per-part submission; masks/blends and incompatible ranges do not coalesce. The
merged path replaces original submissions rather than running underneath them.
Colour geometry, poses, LOD, lights and simulation quality remain unchanged.

## Shadows and view targets

Directional cascades, point/spot allocation, budgets and gameplay exposure are
owned by [the lighting system](LUCIFER_V2.md). Exact shadow reuse can cross frames
when the complete relevant key is unchanged; every selected dirty chart is drawn
before its consuming colour pass. Specialized/unknown presentations conservatively
redraw. Do not apply the older same-sample-only cache restriction to this system.

Target scopes flush pending work before switching views and restore parent
framebuffers, viewport, camera and complete HDR continuation. Lighting/weather/
material policy remains caller-owned. Camera textures retain scene-linear data
for material consumers; display resolve applies exposure/tone mapping once.
See [camera authoring and lifecycle](CAMERA_TARGETS.md).

The editor's Scene/Game presenter controls which primary view advances presentation
cadence. A hidden Game tab does not render merely because its retained target
exists. Auxiliary camera work is explicit; additional views do not step simulation.

## Uploads and native compute

Persistent uploads use three bounded pages, up to 4 MiB per page, sized from actual
pass demand. Replacement growth can temporarily retain both allocations until
completion; failure retains the previous valid storage. Timestamp-query availability
owns upload-page retirement where supported, with bounded polling/deadline handling.
Unsupported timing/persistence capabilities use exact orphan uploads. This is not
a general replacement for compute/readback visibility barriers.

`ComputeDevice` is a C++ extension, not a game-side scripting API. It initializes
only on demand and validates the current context; selected portable/GLES/WebGL
profiles report unsupported. Defaults are 64 MiB, 256 buffers and 64 kernels.
Handles are owner/generation checked. Callers bound dispatch/index access and
publish the actual storage/vertex/indirect/CPU-consumer barrier after writes.
Diagnostic readback blocks and is unsuitable for ordinary frame-loop observation.
The [Linux Vulkan bridge](VULKAN_INTEGRATION.md) lowers supported buffer and
dispatch operations to Vulkan. `ComputeDevice` provides no general
image-allocation API.

## Diagnostic controls

| Setting | Meaning |
| --- | --- |
| `JUDAS_GL_PROFILE=auto|portable|modern` | Select validated capability policy; unsupported forced profiles reject |
| `JUDAS_RENDER_BATCHING=0` | Comparison control for batching |
| `JUDAS_SOLID_MESH=0` | Use the general fragment program for all mesh draws |
| `JUDAS_FILTER_SINGLE_DEPTH=0` | Include every eligible one-instance depth draw in the dense prepass |
| `JUDAS_PERSISTENT_UPLOADS=0` | Use portable upload ownership for comparison |
| `JUDAS_SHADOW_REUSE=0` | Draw selected charts without cache reuse |
| `JUDAS_SHADOW_COALESCE=0` | Retain original per-part shadow draws |
| `JUDAS_LIGHT_LISTS=auto|texture|cpu|compute` | Select the supported light-list transport policy |
| `JUDAS_PROFILE_RENDER_DETAIL=1` | With profiling active, aggregate material and GL draw CPU elapsed times |
| `JUDAS_GPU_DIAGNOSTICS=1` | Bounded native debug callback; see [diagnostics](PROFILER.md) |

GL-call elapsed time can include driver waits and is not GPU execution time.
Do not add nested scopes or overlapping CPU/GPU intervals to claim frame cost.
Changing shadows/quality for a test is not a fidelity-preserving optimization.
The [whole-application policy](WHOLE_ENGINE_PERFORMANCE.md) and
[qualification matrix](DEVELOPMENT_READINESS.md) specify measured boundaries.

Portable policy tests on NVIDIA do not certify every GLES/WebGL device. Failed
shader/resource/required capability preparation must surface an actionable error;
feature support and actual device qualification remain separate.
