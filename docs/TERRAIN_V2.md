# Create a landscape and edit across a seam

Create one tile and add a matching neighbour. Brush across their shared edge. Inspect the visual surface and collision from both sides. Apply an edit, undo it and reopen the saved scene. Editor footprint discovery and script publication have different admission limits.

## Create and edit a landscape

Open `projects/terrain_v2_workshop/terrain_v2_workshop.judasproj` with the editor.
With a saved project open, choose **Window → World → Terrain tools**, then **New landscape**. Choose a source type from
Flat, Highlands, Island or Import heightmap. The transaction writes source/native
asset/preview/recipe, creates the scene owner, selects it and opens brushes.
Add component → New landscape uses the same workflow.

To replace a floor, explicitly choose **Replace selected ground**. Undo preserves
its identity, scripts and children while restoring the prior appearance/collision.
An old enabled floor underneath a landscape still blocks an excavated tunnel.
Gravity keeps its authored bounds; enlarge them for a larger landscape.

**Extend a map.** Select the landscape, choose **Add neighbouring tile...** in
the Inspector and point at a side to preview its outline in Scene. Choose the
side to create and select the new tile. Save the scene to keep it. Undo
removes the new placement in one step. The original tile stays untouched.

The new tile has its own source and collision. It matches the height and paint
samples along touching edges and eases into a level interior. Subsequent
single-tile sculpting edits just that tile. Roads, water and gravity regions
are separate. Finish any draft before adding a neighbour. Use visible,
unrotated planar roots with collision and matching grids, base heights and
paint layers, up to 513 samples per side. Choose a free edge without a cave
or rock edit crossing it. Planet charts use their existing planet workflow.

**Sculpt or paint across tiles (Experimental).** Select one landscape and choose
**Sculpt** or **Paint**. Drag across edges or a four-way corner in Scene.
The Inspector shows the number of connected tiles. Undo reverses a stroke in
the preview. **Apply terrain** switches only the changed tile revisions in one
scene edit, including every owner of a changed shared sample. Save the scene.
Scene Undo restores all previous references. A failed cook can leave unused
revision files but cannot publish half a seam.

The preview covers a complete rectangular block or row of matching tiles
connected by full edges. This editor uses adjacency within the current scene,
not a persistent world ID. Check placement before joining separate regions.
Matching heights, weights, layer definitions and base elevation are required.
The brush rejects holes, overlapping or incompatible neighbours, shaped water
beds and volume edits. Limits include 524,288 planar cells (1,048,576 preview
triangles), 1,024 active chunks and 4,097 samples per preview axis.
The component is admitted as a whole even for a small stroke. A corner-only
neighbour cannot be edited across a diagonal. Planet charts retain their
protected rim. This does not add navigation links or change gameplay brushes.

For a smaller scope use **Edit both tiles** or **Edit across a seam**, or
Ctrl-select two matching neighbours. Unselected edges stay protected.
For local caves and rock use **Single tile (caves / rock)** before sculpting.
Local edits can break the edge match. Materials remain per source.
Finish the brush draft before using
[Draw road](ROAD_SPLINES.md#cross-a-shared-edge) or
[Draw river](PROJECT_SETTINGS_AND_WATER.md#basic-water-river).
Grade before shaping a river. Roads discover matching terrain automatically on Experimental.
Basic and Advanced Water discover connected beds from the same draft.

### Connected authoring boundaries

The editor discovers the brush preview from one selected owner. Each sample
in the joined lattice maps back to every tile that owns it. Apply checks the
scene, placements and asset fingerprints again before cooking. The scene
transaction installs the new render and collision references together.
A shared height does not guarantee identical lighting normals between
independently cooked meshes.

Connected authoring sequence on Experimental:

1. Roads and junctions now use the connected preview. Explicit grading
   publishes changed owners together with the road.
2. Basic Water uses the old and new beds together. Moving a channel restores
   the old margins from dry snapshots and updates one shared recipe.
3. Advanced Water checks the actual domain against the scene budget of
   262,144 cells independently of the number of terrain owners.
4. [Sculpt across planet](PLANETARY_TERRAIN.md#sculpt-across-planet-experimental)
   adds hills and ridges across projected charts, including cube-face
   transitions on the underlying globe. Paint terrain crosses matching attached
   patches on one face. Paint globe spans cube faces and matching colour or textured
   patches, including their outside edges. Local source3 brushes retain their
   protected rims.

Runtime publication stays separate. [Gameplay terrain](judasjs/terrain.md)
uses immutable backing and bounded sample overlays, including the existing
65,536-change paired dab limit. Cross-tile navigation still needs authored
links. Neither system consumes the editor preview.

**Painted contact surfaces (optional).** Select the landscape, open **Materials**
and expand a layer under **Surface materials**. Enter a **Contact surface** name
matching the gameplay profile, such as `gravel` (1–48 ASCII letters, digits,
underscores or hyphens). This copies no asset settings and creates no asset link.
**Apply surface materials** records the layer changes together in terrain Undo.
**Save & update** publishes the source and playable data.
Paint that layer normally. Clearing the field restores the collider default.

[Cast hits](judasjs/physics.md) and [wheels](judasjs/wheels.md) use the actual
collider and hit point. On a planar landscape the largest bilinearly sampled
published weight wins, with the first layer winning ties. A blank winner,
unavailable data, planet chart or landscape with any volume edits uses the
body profile or null. A road above the ground keeps its own identity.
Only `surface` varies by paint. Physical material IDs, friction, restitution
and visual textures stay independent. Older tools may drop this optional
`layerSurfaces` metadata when rewriting a source.

Select a landscape in the Hierarchy. Choose **Sculpt** or **Paint** in the
Inspector and drag in Scene. Pick the tool, radius and strength in the same
card. Escape during a stroke cancels it. Escape between strokes in Scene
turns off the brush. **Materials** lets you change layers without sculpting.
The separate Terrain tools window also supports **Edit landscape → Select
landscape**. One gesture is one Undo item. **Save and update playable terrain**
(**Save & update** in the Inspector) publishes source and cooked products.
Save the scene separately. Pending
or unsaved terrain work remains visible and must be completed/discarded before
conflicting publication. The editor never applies a worker result to a different
project or source revision.

The Workshop's project-owned controls are WASD/mouse, Space, left/right remove/add,
T tunnel tour, F6/F7 save/load and Escape pause. Wait for the queued tunnel before
walking through it. Use the [planet workshop](../projects/terrain_v2_planet_workshop/README.md)
for geographic charts; its source descriptor owns the absolute frame.

## Source, native products and tools

`JudasTerrainV2` source describes regular height samples and local volume edits.
`v2-pack` produces a native `.judasterrain` asset. `v2-native` creates its model
preview/receipt through the shared authoring publication service; it is not the
retired full-mesh runtime bootstrap. Inspect a tool's `--help` from the matching SDK.

From the source checkout (replace `build/` with the installed SDK directory
when using its matching tools):

```sh
build/judas_terrain_author v2-new /tmp/landscape.source flat 65 1 123 2
build/judas_terrain_author v2-validate /tmp/landscape.source
build/judas_terrain_author v2-pack /tmp/landscape.source /tmp/landscape.judasterrain
build/judas_terrain_author v2-native /tmp/landscape.source /tmp/landscape.judasmodel
```

Use caller-owned new outputs; valuable source files are not disposable. Heightmap
input uses `v2-heightmap IMAGE OUTPUT SAMPLES SPACING MIN_HEIGHT MAX_HEIGHT`.
Planet generation uses `v2-planet`; [planet authoring](PLANETARY_TERRAIN.md)
specifies its separate descriptor. The editor and CLI call `TerrainCook` and the
same source codecs/validators, not independent implementations.

A native `terrain.asset` component initializes the landscape before scripts start.
The owner is root, unit scale and static. Translation/rotation update derived
collision; live scale or incompatible motion authority rejects. Generated chunk
bodies retain terrain-entity query ownership rather than becoming game entities.

## Runtime edits and publication

[The scripting reference](judasjs/terrain.md) is authoritative for exact options.
`createLandscape(sourceJson)` is for a procedural owner; do not initialize an
already asset-backed owner again. `brush` adds/removes local volume material;
`surfaceBrush` raises, lowers, flattens, smooths or paints sampled surfaces.
For one gameplay dab across matching planar tiles, call it on the hit terrain
with [`connected: true`](judasjs/terrain.md#runtime-landscape-sculpting-and-painting).
The existing single-owner and explicit pair options remain available.
Volumetric smoothing is not supported.

Check `state.ready` and `state.busy`. A busy owner returns false instead of
accepting another edit; invalid/no-effect/out-of-bounds edits report an error.
Points use the current local simulation frame. Replacement source, collision,
queries and navigation publish coherently; failed preparation retains the last
complete revision. Painting does not replace physical colliders. Localized
invalidations preserve unrelated GPU pages and unchanged collision geometry.

The editor reuses `HeightLod` and stitched runtime grids with a two-pixel geometric
error target. Brush interests pin affected chunks to full resolution. Cave and
planetary chart meshes retain their real geometry. Picking remains full resolution;
render LOD never becomes physical collision. Preview pages have their own bounded
32 MiB cache and borrow current material weights.

## Residency and failure semantics

[Residency](TERRAIN_V2_RESIDENCY.md) separates sampled-source access, exact leased
collision products and GPU pages. Per-owner caches are independent; camera
visibility is not permission to remove physical support. Physics, motors, wheels,
casts, navigation and particle snapshots acquire actual geometry. Grid-water
occupancy reads the immutable source, including excavation air.

Edits spill private checked products before publication. Spill data is disposable
preparation storage, not an automatic game save. Missing/corrupt required pages
produce errors rather than empty collision. Budgeted caches cannot silently evict
pinned products; excessive simultaneous demand reports a resource failure.

Declared bounds include eight owners, 1,024 chunks per owner, 65,536 durable raster
changes and an 8 MiB continuation string. Split large editable worlds into regions.
The cache limits exclude shared assets, navigation, driver allocations and temporary
worker products; use whole-process and GPU accounting alongside terrain counters.

## Save, reload, export and composition

Use ordinary SaveService slots to retain gameplay edits. Asset-backed saves record
base identity plus sparse changes/journal; procedural saves include a complete
native source. A changed base requires explicit compatibility policy. Cold load
reconstructs physical terrain before publishing the replacement world. Derived
body handles and prepared-page files are not durable identities.

Native terrain assets follow normal asset dependency closure and moved exports.
Source authoring files are not hidden runtime dependencies. Regional suspension
and origin shifts have explicit participant admission rules; see
[world streaming](WORLD_STREAMING.md), [assembly travel](ASSEMBLY_TRAVEL.md) and
[planetary terrain](PLANETARY_TERRAIN.md). A single nearby physics chart is not
simultaneous planet-wide dynamics or arbitrary-world streaming.

## Implementation and checks

Source ownership is under `src/terrain`: source/codecs, surface and volume edits,
`TerrainCook`, `HeightLod`, `RenderPages`, collision preparation and persistence.
`TerrainV2PreviewRenderer` owns editor presentation; `WorldTerrain` integrates
normal world ownership; the terrain scripting module delegates to those services.
The registered terrain gates cover editor image/depth parity, edits, collision,
queries, regional lifecycle, planet charts, residency and fresh-process saves.
Actual author/cook/export/relocate/cold workflows are recorded in
[development readiness](DEVELOPMENT_READINESS.md). Functional checks are not a
promise that every landscape/device/workload meets a frame budget.
