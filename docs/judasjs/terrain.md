# Edit a surface or publish a road

Choose a live terrain owner and test a small brush within bounds. Check acceptance and wait for publication before querying the new surface. A rejected edit must leave the old terrain available. Road geometry and grading are distinct requests.

`entity.terrain.createLandscape(sourceJson)` initializes an opt-in sampled
landscape on a root, unit-scale static owner. `sourceJson` is a serialized
`JudasTerrainV2` source, not a model asset ID. Its regular heightfield and local
excavations share one source and one collision publication boundary. Use
`terrain.brush(point, {kind:"remove"|"add", radius})` to excavate or
add material. Points use the current simulation frame, including after an origin
shift. Volumetric smooth is unsupported; surface smoothing uses `surfaceBrush`.

`terrain.state` additionally reports `chunks`, `volumeChunks`, and
`pendingChunks`. `bytes` is a CPU geometry/source estimate, **not** total process,
BVH or GPU memory. `prepareMs` is worker preparation elapsed time;
`publishMs` is owner-thread publication time. Do not interpret either as FPS.
A pending edit is explicit backpressure; check `busy` before another edit.
Independent V2 owners can
prepare concurrently. A busy owner returns false without submitting another
edit. Translation and rotation update all derived colliders; live scaling and
motion-authority changes are rejected explicitly.

The ordinary runtime-terrain save/streaming participant captures the landscape
source and excavation journal. An authored `terrain.asset` component initializes
native landscape data before scripts start; it does not require
`createLandscape`. Do not initialize that owner a second time. Asset-backed saves
store the base asset identity/fingerprint and journal; procedural sources store
a complete native snapshot (8 MiB save-string limit). A changed base requires an
explicit content migration. Derived chunk body handles are transient. Query
results resolve to the owning terrain entity, and ignored-terrain query filters
include its generated chunk bodies. Save/load restores native geometry before
publication. Graphics material state does not own physical terrain quantity.

Editable example: `projects/terrain_v2_workshop`. Native assets, local planetary
excavation, independent residency, SDK exports and cold restoration share the
[current terrain pipeline](../TERRAIN_V2.md). See
[the qualification boundary](../DEVELOPMENT_READINESS.md) for actual platform scope.

### Runtime landscape sculpting and painting

`terrain.surfaceBrush(point, options)` applies a deterministic surface dab to an
initialized V2 landscape. `kind` is `raise`, `lower`, `flatten`, `smooth` or
`paint`. Radius is source-local metres, from sample spacing through 128 m.
Strength defaults to 0.25 and must be finite, 0–10; raise/lower use metres per
dab, while flatten/smooth/paint blend with a falloff and saturate their blend at
one. `height` defaults to zero and specifies the flatten target in **source-local
height**, even when the landscape is rotated. `layer` defaults to zero and must
be an integer 0–3. Paint uses the same four material layers as the editor.

```js
if (landscape.terrain.state?.ready && !landscape.terrain.state.busy) {
  landscape.terrain.surfaceBrush(hit.point, {
    kind: 'raise', radius: 3, strength: 0.15
  });
}
```

For an authoritative gameplay dab across live tiles, use the terrain returned by
the physical hit. The engine discovers the full circular footprint, including the
diagonal tile at a shared corner. No list of neighbours is needed.

```js
if (hit?.entity?.terrain.state?.ready) {
  const queued = hit.entity.terrain.surfaceBrush(hit.point, {
    kind: "smooth", radius: 4, strength: 0.6, connected: true
  });
  // If busy, retry later. On success wait for the hit owner's busy flag to
  // clear, then check state.error before saving or issuing the next dab.
}
```

Keep the complete disc on active, enabled, upright planar heightfields at the
same base elevation. Origins must align exactly on the hit tile's grid.
Tiles need identical sample dimensions, spacing and material layers. All shared
heights and weights read by the local brush window must agree. Gaps, overlaps,
excavated owners and unsupported charts reject the operation. This option does
not stream missing regions, alter other elevations or infer links between
navigation surfaces. Use it from authoritative gameplay outside presentation.

One read window includes a one-sample smoothing halo and alignment padding,
with up to 131,072 lattice samples. A dab can change at most 65,536 owner
samples, counting all seam copies, and replace up to 1,024 collision chunks.
The [resident cache bounds](../TERRAIN_V2_RESIDENCY.md) and eight-owner
ordinary creation and full-world restore limit still apply. Every participant
remains busy until publication. An unchanged participant retains its revision.
A failed preparation or removal of a participant cancels the group. This uses
ordinary gameplay saves and creates no editor history or authored asset changes.

For an explicit pair instead, pass just the second live entity's stable ID.

```js
landscape.terrain.surfaceBrush(hit.point, {
  kind: 'smooth', radius: 4, strength: 0.6, neighbour: adjacent.id
});
```

Both landscapes must be axis-aligned, unit-scale planar grids at the same elevation,
sharing a complete X or Z edge. Match dimensions (up to 513 × 513), spacing,
layers, shared heights and paint weights. Excavated surfaces and planet charts
are excluded. The dab must change both owners and at most 65,536 samples total
(counting both copies of the seam). Each owner's persistent limit still applies.
Smoothing reads across the edge. Both owners stay busy until their replacements
are ready together. Check both states for errors before saving. Existing live
navigation surfaces refresh independently in the same publication step. This
does not create navigation links. Omitting `neighbour` and `connected` retains single-owner
editing, which can leave an unmatched edge if you brush across a boundary.

Points use the current simulation frame. Source rotation/translation is applied
by the engine. One busy owner returns false; invalid/no-effect/out-of-bounds dabs
throw. Painting queues no collision extraction and preserves collider identities.
Sculpted geometry publishes atomically with its source and visual revision; old
support remains usable while preparation is pending. Excavation and surface
changes coexist, including at chunk corners. This edits the height raster under
the excavation journal; it is not a smooth 3D SDF sculpting operation.

Native asset-backed saves now preserve exact changed height/material samples as
a versioned sparse override, alongside the base fingerprint and volume journal.
Repeated dabs replace sample values rather than growing a brush-history log.
The current bound is 65,536 distinct changed samples per native landscape; an
edit exceeding it is rejected before publication, retaining the previous source.
Procedural sources continue to use complete native snapshots within the existing
8 MiB save-string limit. Existing journal-only reference saves remain readable.
Invalid sample indices, weights and changed base assets are rejected.

Independent baked navigation surfaces require explicit rebaking. Source-owned live navigation follows terrain publication. Advanced Fluids V2 uses its own current collision preparation; no retired liquid bake is produced.

Native landscapes can opt into source-owned navigation through the existing
Navigation Surface component, using an empty baked-asset reference. The editor's
**Live terrain navigation** option configures it. See [navigation](navigation.md)
for coverage, actor steering and publication details. Geometric changes update
both support and routes; material painting preserves both collider and navigation
identities. Native navigation remains optional.

## Native Terrain V2 residency counters

Native landscapes page source samples and exact collision separately from visual
LOD. Camera visibility never removes physics support. The state object exposes
`sourcePageBytes`, `sourcePageBudget`, `sourcePages`, `sourceEvictions`,
`collisionPageBytes`, `collisionPageBudget`, `collisionPages`, `collisionEvictions`,
`gpuPageBytes`, `gpuPageBudget`, `gpuPages` and `gpuEvictions`. `pagePrepareMs` is
the last GPU page preparation/upload; `worstPagePrepareMs` is its high-water mark,
not a sum for the current frame. `bytes` is a current CPU payload estimate for
landscapes.

Caches allocate on demand. A pending edit retains old collision until complete.
Resource pressure or damaged pages report errors rather than becoming empty
terrain. The existing native save identities, sparse override limits and project
save workflow are unchanged. See [terrain residency](../TERRAIN_V2_RESIDENCY.md)
for cache budgets, working allowances and ownership.

## Gameplay roads

Use `terrain.setRoad(points, width)` on a dedicated root entity with a static
box body, unit scale and a visible renderer. Set the box small and place it
away from the driving line. On success the road replaces its display and
collision. Use a separate owner for a landscape. No parent, sensor, planet,
deformable or navigation surface is supported on the road owner.

```js
const route = this.entity.terrain;
route.setRoad([{x:0,y:0,z:0},{x:0,y:1,z:-16,bank:-4},{x:5,y:0,z:-32}], 7);
```

Supply 2–32 owner-local metre points. Heights can vary. An optional numeric
`bank` per point interpolates in degrees from −35 to 35 (default zero).
Positive bank raises the right edge along travel. Keep sampled slopes within
30 degrees and avoid folds. Banked recipes require a JROAD2 reader. Existing
JROAD1 recipes still load with zero bank. Use at most 256 m total
control polygon length and 4–16 m width. Use a simple open bend without
crossings. Replace the entire list to edit. Call during setup or an occasional
fixed update, before driving onto the changed section. Generation and collision
cooking are synchronous. Invalid input throws and leaves the previous road
intact. Success returns true and increments the live terrain revision. The
renderer uploads the replacement on draw. No project assets are created.
Full-world saves include the recipe and rebuild it before script restore.
Create in fresh start only. Save the controls in script state as well if you
need to edit the list after loading. There is no automatic terrain grading,
traffic, implicit connections, navigation rebake or vehicle relocation.

### Runtime T junction

Use one dedicated road owner for the entire planar T. Supply five local
points in order: centre, heading handle (at the forward mouth), then the
fixed outer ends behind, right and ahead relative to that heading.
For example, looking down −Z makes the branch run along +X.

```js
const back = {x:0,y:0,z:32}, right = {x:36,y:0,z:0}, ahead = {x:0,y:0,z:-40};
function placeT(z) {
    return route.setRoad([{x:0,y:0,z},{x:0,y:0,z:z-9},back,right,ahead],7,{junction:"T"});
}
placeT(0);
// On a later edit, keep all three outer ends and reconnect the mouths:
placeT(-2);
```

Choose a width of 5–12 m. Measure the approach geometry in plan view.
All three mouths are the same distance from
the centre, at least 1.1 widths. Extend each outer end at least two widths
past its mouth with sideways offset at most half a width. The combined
three arms including the centre-to-mouth distances have a 256 m control
polygon budget. Replacing this assembly never moves independent roads.
An invalid edit throws before swapping the visual mesh, collision and
recipe. The centre, heading handle, and right outer end define the deck plane.
The other anchors must lie within 1 mm of it. Set all heights equal for a
level T, or set a slope of up to 8% in the steepest direction. The arms and
centre share that plane, with zero `bank` at each control. Full-world restore
rebuilds the deck from the JROADT controls. Sloping recipes require a build
with planar T support.

To grade a planar T on one eligible landscape, opt in with
`{junction:"T", landscape:ground.id, shoulder:2, clearance:0.15}`.
To span a shared edge, include `neighbour: adjacent.id` in those options.
Both tiles must be live, share a complete X or Z edge at the same base
elevation, and have matching sample dimensions, spacing, paint layers,
and edge heights and paint weights. The selected tile or pair must contain
all three arms, the junction deck, a square margin of one sample spacing,
and the shoulder. A paired grade must change both tiles.

The grade blends from the contact triangles across one terrain grid. The
shared edge receives identical heights in both tiles, and paint is preserved.
The road and both tiles publish together in the same gameplay call. Full-world
restore loads the saved terrain edits and rebuilds the road separately.

Run the paired T test on a Linux desktop with Pillow and matching
Vulkan-enabled `judas_editor`, `judas_export` and `judas_terrain_author`
tools. Use a fresh output directory.

```sh
python3 tools/workspace_storage.py run -- python3 -B tests/test_runtime_tee_pair_grade.py build/native build/tee-pair-grade
```

It checks the explicit pair, rejects invalid or busy edits, and verifies
continuous four-wheel road contact through the terrain seam, including
after a cold load of the native export.

Run the sloped-deck checks with the same tools. The fixture crosses the
junction or turns from its stem, with clearance probes at all three mouths
and the terrain seam. Each run checks cold restore of the road and its two
grades.

```sh
python3 tools/workspace_storage.py run -- python3 -B tests/test_runtime_tee_slope.py build/native build/tee-slope-through --drive through
python3 tools/workspace_storage.py run -- python3 -B tests/test_runtime_tee_slope.py build/native build/tee-slope-left --drive left
python3 tools/workspace_storage.py run -- python3 -B tests/test_runtime_tee_slope.py build/native build/tee-slope-right --drive right
```

### Runtime crossroads

Pass `{junction:"X"}` to build one four-arm deck on a dedicated upright
static road owner. Start with the centre and heading handle. Add the four
outer ends behind, right, ahead and left of that heading, in that order.

```js
const controls = [
    {x:0,y:0,z:0}, {x:0,y:0,z:-9},
    {x:0,y:0,z:35}, {x:35,y:0,z:0}, {x:0,y:0,z:-35}, {x:-35,y:0,z:0},
];
const deck = controls.map(p => ({...p, y:0.025*(p.x-p.z)}));
route.setRoad(deck,7,{junction:"X"});
```

Use equal heights for a level crossroads. For a slope, the centre,
heading handle and right outer end define a shared plane. Keep the other
ends within 1 mm of the plane and the steepest local grade at 8% or less.
Use zero bank at every control. Width, mouth spacing, approach alignment,
and the 256 m combined approach budget follow the T rules above.
Full-world saves restore the four arms from a JROADX recipe. A sloped
crossroads requires a build with planar crossroads support.
To grade the whole deck and all four arms, supply a `landscape` and optionally
an explicit matching `neighbour`, using the same footprint and publication
rules as the T.

Use fresh output directories with the same desktop test tools. Run the
crossroads fixture with `--drive through`, `--drive left`, or `--drive right`.
Add `--sloped` to use a 3.54% plane. The fixture checks all four mouths, the
terrain seam, and cold load of the driven route.

```sh
python3 tools/workspace_storage.py run -- python3 -B tests/test_runtime_tee_slope.py build/native build/cross-through --crossroads --drive through
python3 tools/workspace_storage.py run -- python3 -B tests/test_runtime_tee_slope.py build/native build/cross-slope-through --crossroads --sloped --drive through
```

### Explicit road grading

Pass a third argument to request cut and fill on one gameplay landscape or
two matching full-edge neighbours. Omitting the landscape option leaves
terrain alone.

```js
const built = route.setRoad(points, 7, {
  landscape: ground.id, neighbour: nextTile.id, shoulder: 3, clearance: 0.15
});
```

Use live, enabled, axis-aligned owners. Only planar heightfields without
excavations, up to 129 × 129 samples and 64 chunks per tile, are supported.
Keep the route plus its half width, one sample spacing and shoulder inside
the selected bounds. Clearance drops the bed below the road by 0.02–1 m
(default 0.15 m). Shoulder blends back to the original surface over 0–20 m
(default 2 m). Paint stays intact. Both selected tiles must actually change.
Slopes and banks can require additional cuts under the generated triangles.
Grading rejects folds, cuts below the grid floor and checks exceeding two million sample visits.

A busy landscape returns false. Retry later. Invalid grades, including a
no-op, throw without replacing the prior road. This bounded operation waits
for terrain preparation before publishing both the grade and road in the
same gameplay call. Use it for occasional construction away from actors,
never continuously while dragging. It may stall the frame. Full-world saves
restore terrain deltas and road geometry separately without grading again.
Moving a road later does not undo previous earthworks. Rendering still uses
normal terrain LOD and page residency. Do not assume visual alignment at
every distance or with arbitrarily steep terrain.
