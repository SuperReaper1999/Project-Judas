# Grid Water V2 presentation

## Physics and presentation

The coarse native grid owns water quantity, pressure, transport, air and body
loads. Its binary64 ledgers and existing physical tests are unchanged. Rendering
uses float32 heights, normals and optical intervals in the grid's local chart;
origin shifts are handled by the existing world origin and field revision.

`fluid/GameWaterSurface` reconstructs connected visible water layers. Consecutive
occupied coarse cells form a visible column rather than separate glass sheets.
A genuinely dry cell preserves the gap between different pools or cave air.
Sub-2 mm films stay physical but do not generate shimmering render sheets.

Moving-body exclusions are continued from wet witnesses through the whole
connected exclusion, across open **static** connections. Equal-distance fronts
blend their witnesses deterministically; a large/held body cannot leave an
unfilled interior simply because it spans more than one cell. Ordinary dry cells
and separate dry layers are not filled. The opaque body normally hides this visual continuation;
a CharacterMotor capsule must not leave an apparent air cavity around its camera.
A closed wall does not give a dry swimmer an optical water volume. This field is
never passed back to physical immersion, forces, gas pressure or inventory.

Fine surface topology uses one patch per column water run, cubic interpolation
and clipped shorelines. The renderer labels continuous sheets after assembling
the linked grids. Side neighbours in the same or successive height cells share
a sheet even where a shallow film on a slope has no vertical overlap. CPU
clipping and GPU reconstruction then use the same samples at a shared edge.
An empty column or a full dry cell between runs still separates them. Where a
sheet folds over itself (two runs at the same horizontal position), interpolation
falls back to local vertical overlap to preserve cave air. This is an optical
approximation at grid resolution and cannot resolve subcell barriers or spray.
Dry atlas entries link to the next wet run, so CPU/GPU
lookups skip empty vertical spans instead of scanning every cell. Close,
medium and distant views use four, two and one subdivisions per physical cell.
Changing heights/normals are reconstructed in the vertex shader; the fine mesh
is retained until its footprint/layers change or its reference needs reanchoring.
During a rebuild, all vertices on a patch reuse the same 5 × 5 neighbourhood
of eligible layers. Each vertex still evaluates its own cubic weights.
Each surface owner retains up to three LOD meshes. Camera visibility and layer
masks exclude hidden owners. Frustum culling skips an entire surface when none
of its regions is in view. Hidden **physical** water can still flow and exert
forces on bodies.

## Connected tanks

An explicit reciprocal X or Z connection, including a legacy pair, lets adjacent
tanks share one visible surface, wave origin and underwater path. Simply placing
two tanks side by side leaves their boundaries intact. Looking down a connected
channel should show the far wall without a line at every join. A T still has
two dry recesses and visible outer banks. A solid divider still blocks the view.

The renderer assembles the existing intervals in a common grid chart. It tracks
every visible member's identity and revision, including changes to a neighbour
while the first tank is paused. When colours or opacity differ, the surface
interpolates local styles and the underwater pass weights them by opacity and
distance along the submerged ray. These are optical approximations. Each tank
keeps its own simulation, quantity, save state and authored appearance.
For a common tint and at most one wet run per column, the shader reads the
four neighbouring intervals together. The compact table distinguishes a dry
column from the empty space outside a branch. Multiple layers retain the 3D
interval search.

The enclosing chart, including dry space between branches, is limited to
262,144 cells per connected surface. If it would exceed that limit, or two
tanks in the same network also touch across an unlinked face, the renderer
keeps separate surfaces. Visible seams can remain in these cases.

## Renderer ownership

`render/WaterPass` owns lazy shader programs, a reusable colour/depth snapshot
and per-surface field textures. Atlas packing retains every physical cell's 3-D
identity without imposing a 3-D texture-axis limit. Only changed field revisions
upload. Refraction scratch allocations grow in small buckets and are reused by
smaller cameras rather than reallocating for every split-screen/secondary view.
Mesh destruction retires its field texture; renderer shutdown clears all owners.

Finite water closing faces defer to existing opaque scene depth when a pool wall
occupies the same interface. A small depth-precision tolerance is visual only;
neither collider nor surface is moved. Exposed water boundaries remain visible.
On top, refraction and the water colour taper over the final few centimetres
at an opaque intersection, using the original view ray. Sand exposed by an
actual ridge or a retreating wave can still show through the wash.
Reflections on steep closing faces locate the depth crossing between successive
samples within the configured probe budget, reducing bands over flat floors.

`render/WaterShaders` owns the portable shader sources. Above water these provide
continuous animated normal detail, small depth-tapered waves, depth colour and
refraction with a foreground rejection test. Fresnel reflections use bounded
screen-space ray queries, the existing environment radiance when available, or
the authored sky colour. Lighting follows scene sun/ambient values. Shoreline
foam uses the upper current of each connected vertical water layer, its
local depth and the shape of the moving crest. A dry gap separates the
currents of stacked layers. The white wash is a visual cue only. It adds
no water, momentum, spray particles or physical bubbles.

### Wave motion between simulation steps

On a single wet sheet, neighbouring samples soften the visible crest by at
most a tenth of a cell and a quarter of the local depth. Crest foam builds
and fades over separate time scales (25 and 85 ms). Two optical history
values per column keep this response independent of display refresh.
Stacked layers keep separate surfaces. Physics, swimming and saves use
the original water quantities.

Each visible run carries two samples of its height, wash strength and horizontal
surface current. Presentation uses the same interpolation fraction as moving
bodies. Extra frames between the 60 Hz simulation steps can show a moving
crest without extra solver updates. A still or deep flat surface does not
produce foam merely because the camera sees the bed.

Wash builds and fades over short intervals (40 ms rise and 120 ms decay time
constants). Two overlapping noise patterns travel with the local current and
reset while invisible. The detail drift is smoothed over 70 ms and capped at
1.5 m/s. Physical velocity, immersion and buoyancy use the original simulation.
A newly wetted column gets its actual height immediately. The dry footprint
remains discrete at the solver resolution. Large level changes, a changed
grid group, a restore or a gap of more than 67 ms start fresh visual history.
Saves contain no foam cache.

The extra upload has two float4 samples per horizontal column. Stacked fields
use two per voxel to keep the layers separate. A full 262,144-cell stacked
field therefore adds 8 MiB for one resident mesh texture. Different mesh
resolutions can retain separate textures. The history is shared across cameras
and does not advance on additional draws of the same tick.

On the upper surface, a screen-space reflection needs an opaque depth crossing.
The shader interpolates the first crossing within the selected probe budget.
If a step overshoots a bank into sky it can use the last opaque depth to
locate a candidate, then checks the actual depth there. Moving crests use
up to four remaining probes to soften the reflected bank silhouette.
It rejects a return below the local waterline and fades uncertain hits near it
into the sky or environment, allowing for the angular spread of the ripples.
The bed still shows through shallow water by refraction. The waterline test
uses the chart's local up axis at the reflecting point, so distant waves and
separate pools at other heights remain approximate.

The underwater pass composites at the end of each camera's world rendering,
before colour output and HUD/UI. It uses the near-plane position per pixel, resolved water
intervals, coloured exponential attenuation and a subtle animated caustic cue.
It also covers sky and the underside of the surface. It shares the surface's wave
phase and blends through a 24 mm near-plane transition band. Opaque scene depth
limits travel; bounded stepping/refinement finds the first visible medium exit.
The scene colour is sampled from a separate copy, never the active attachment.

Basic Water retains its independent prescribed presentation path. Runtime
world rendering excludes Grid Water from their coarse optical map so the new
water is not fogged twice. HDR views keep linear colour until the existing output
transform; display-encoded views decode and encode at the pass boundary. The pass
restores framebuffer, viewport, pixel-unpack, program, vertex-array, texture,
scissor, depth, winding and blend state.

## Current limits

- This is bounded game-resolution water, not a global ocean or microscopic
  geometry renderer. Shorelines and small voids follow the declared coarse field.
- Screen-space reflections cannot see offscreen objects. The environment/sky
  fallback avoids empty reflections; it is not a planar reflection render or
  ray-traced scene. Refraction is a depth-aware screen-space approximation.
- Interface highlights currently use the scene sun, environment and visible
  reflections. This pass does not add a second clustered-light/shadow system.
- Underwater interval stepping can approximate thin gaps along a ray; the actual
  physics and air accounting retain their own, stricter geometry contracts.
- Refraction uses an opaque-depth snapshot. Transparent objects/particles do not
  get exact layered refraction; underwater attenuation of later transparent
  effects uses the available background depth. A separate transparent-water
  compositing solution is not claimed.
- The small wave/ripple/caustic style is currently built in. Fluid Volume colour
  and opacity are authorable; opacity changes absorption/tint, not water mass.
  A clear interface still has reflections. Detailed spray, thick foam, wet lenses
  and volumetric light shafts are not claimed.
- Geometry changes can require a new surface mesh. Larger regions or many
  independent water views still require representative profiling; the maximum
  physical cell budget is not a rendering performance guarantee.
- Linux native and forced portable checks are separate from Windows, Android and
  browser hardware qualification. No new device coverage is implied.

## Inspect and measure

Open `projects/water_v2_workshop/water_v2_workshop.judasproj`. Test calm water,
grazing views, the steps, floating/sinking props, B splashes, F circulation and
F6/F7 saves. Swim and look both along the pool and upward through the surface.
Move repeatedly across the waterline; inspect tilted, radial and original basin
scenes with 1/2/3/4. Check that the physical level changes when adding/draining,
while decorative waves never change the quantity ledger.

```sh
cmake --build build --target judas_water_visual_tests -j2
build/judas_water_visual_tests /tmp/water-visual-quick
build/judas_water_visual_tests /tmp/water-visual-measured --measure
JUDAS_GL_PROFILE=portable build/judas_water_visual_tests /tmp/water-visual-portable
JUDAS_GRAPHICS=vulkan build/judas_water_visual_tests /tmp/water-joins-vk --connected-only
```

The connected controls compare the same submerged target across a single
pool and linked tanks on both axes. They also exercise a real divider, dry and
hidden neighbours, a drain, mixed tints, the Workshop corner and the exposed
branch bank. The shallow-bed control compares the same water against a
sky-only reflection reference. Submerged sand must transmit its colour without
also appearing as a reflection. An above-water post must still reflect.
For a moving swimmer, run `tests/test_water_exchange.py` with
`JUDAS_TANK_NETWORK=chain` or `branch` using the desktop build directory and
a fresh output path under the workspace guard.

For a sloping beach, play [Terrain Coast](../projects/terrain_coast_demo/README.md).
Use **1** and **2** to change the sea level and **W** to toggle the physical
wave maker. Look for a continuous water surface over the visible sand.
The exposed bank and red marker can reflect. Toggling the wave maker leaves
the shader's small decorative ripples active.

The ordinary gate advances the same 180 physical steps per fixture, captures
all declared views, and samples rendering during the disturbance interval.
`--measure` renders all 180 frames and retains CPU timings and asynchronous GPU
timestamps. `--gpu-only` runs the numerical/GPU/pixel controls for shader iteration.
Measured CPU render submission/presentation includes display waits; use the
`Grid water presentation` and `Grid water underwater` GPU intervals together for
actual GPU water cost (the latter exists only for a camera touching the medium). The
`Grid water visual field` and `Grid water fine surface` CPU scopes separate
snapshot preparation from occasional topology construction. Requested water GPU
texture bytes are reported independently of physical grid memory.

Human acceptance must judge the actual moving game from all these views, rather
than treating any screenshot or numerical gate as automatic visual approval.
