# Build and revisit a planet

Frame the planet in the Scene view. Click the ground to land, then try a small terrain stroke. To add a map pin, choose **Build...**, create a local road, pond or building foundation and apply it. The pin follows the feature automatically. Select it in **Places** to return. Distinguish geographic edits, projected patches and local fluid domains before drawing a road or pond. A site can remain authored while its collision is outside the resident area.

## Editor and lab

Add **Planet terrain** through the ordinary component menu. Inspector controls
radius, double centre, pixel error, budgets, collision spacing/radius, band
amplitudes/wave vectors, and authored raster direction/extent/sample values.
Undo/redo and scene/prefab named properties use the existing editor machinery.
Changing the descriptor replaces the edit preview; Play creates independent state.
The owner must remain identity; use the descriptor centre/rotation for placement.
Editor camera coordinates remain local to the authored chart.

### Sculpt across planet (Experimental)

In Scene, click **Terrain**. With one planet there is no need to select
anything first. With several, select the one you want. In orbit, the first
click brings you down to the spot without making an edit. Use the brush
row in Scene and adjust the radius and strength in the Inspector. The
Inspector's **Terrain** also works on the planet or an attached
landscape. Expand the brush name to see the full list of tools.

Click once for a hill
or drag a ridge through a cube corner. **Raise** and **Lower** take the
amount in metres. **Flatten** follows the starting point's radial height
so level ground follows the curvature. **Smooth** softens relief. Set the
radius to at least two collision spacings, below the planet radius.
**Paint** uses a layer on the globe. Open **More...** for cuts, fills and
local paint on attached terrain. **Work light** lights the edit preview
from the camera for work on the night side. Switch it off to check the
scene lighting. It never changes the saved sun or Play.
Aim down at the ground. The pointer follows the radial height provider,
ignoring props and native excavations.

Release in Scene to apply. The brush stays active between strokes. Dragging
off the globe cancels the gesture. Escape cancels a drag and exits, and
**Done** or **Finish sculpting** returns to selection. Each release creates one Undo
entry including all affected attachments. Save the scene to keep the
result. A stroke touching a protected road grade, bank or bed fails as a
whole. Edit the feature itself to change that ground.

Local metre-scale strokes update sparse 32-cell geographic pages. Every
sample, including the meeting point of three faces, has one saved value.
Repeated passes replace those values. There is no patch or stroke count
per location. A stroke evaluates the original surface once, so doubling
back doesn't add another dose. The editor records up to 128 directions
within 60 degrees of the start. The tool limits sample visits to 1,048,576
and path products to 16,777,216 per stroke. Use a smaller footprint when
a pass would exceed these bounds. Ground arrays have a separate 32 MiB
budget, and the scene still uses a 16 MiB planet descriptor and a combined
height bound below a quarter of the radius. Existing procedural patches
and strokes remain the base. Broad and sub-sample edits on older planets
without geographic pages can still use the original bounded patch format.
The new ground descriptor is version 3 and requires an updated reader.

Choose **Paint globe** to give the planet one four-colour palette.
Click or drag a layer across the bare surface, a cube corner or the outside
edge of attached terrain. The first stroke replaces the fixed globe tint
with the attached palette. A bare globe starts with its own green tint. Layer
1 blends back toward the base. Undo reverts the whole gesture, including
the palette switch. Save the scene and the generated terrain revisions.
Older editors cannot read the optional `paint` field. A scene without globe
strokes keeps its original descriptor and rendering path.

For texture painting, choose **Paint globe**, select a layer and choose a
project texture in **Layer texture**. The next stroke assigns that texture
**everywhere this layer is used** and paints the stroke. Until release,
**Keep existing** cancels a pending assignment. **Colour only** clears the
layer texture on the next stroke. Escape cancels placement. A texture change
recooks all attached patches in the same undo step. The first globe stroke
can adopt an existing matching terrain texture set. Saved texture IDs are
export dependencies even on a planet with no attached landscapes. Older
editors cannot read the optional textures array.

Use a seamless repeating albedo image. The layer colour tints it. Projection
uses three planet-local axes with a four-metre repeat. The pattern rotates
with the planet and shares its origin across cube faces and native patches.
Exposed slopes are measured against radial up on a textured globe. The
texture edges themselves must tile. Custom per-layer periods, normal detail
and arbitrary shader materials are outside this workflow.

Use matching landscapes with white object tint and default material
detail. Inconsistent shared
weights or existing outer-edge paint that disagrees with the globe block
the operation. Local interior weights survive outside the stroke. Creating
a projected source from a painted planet samples its palette and weights.
Paint does not displace the surface or change collider geometry.

Globe paint stores up to 64 ordered strokes totalling 1,024 model-space
directions. Each stroke stays within 60 degrees of its start. Visible tiles
sample the brush on bounded 33 by 33 weight pages (one texel for distant
untouched tiles). Very narrow features may soften or disappear at coarse
detail. Matching edge samples do not guarantee identical shading across
different slopes, normal resolutions or levels of detail.

Choose **Paint terrain** and layer 1–4 to blend toward that layer across
attached Terrain V2 patches. The width field sets the brush radius.
Paint uses existing weights and leaves heights alone. Keep the brush
inside matching attached patches on one face. Painting an uncovered edge,
mismatched materials or inconsistent shared weights is rejected. This local mode leaves the globe unchanged.

Attached native Terrain V2 assets pin the whole provider fingerprint. A
height stroke synchronously recooks **every** attached chart on this planet, even
outside the footprint. It adds the radial change to the existing local
sculpt and preserves layer weights. The outer samples remain tied to the
provider. Save the generated sources and assets with the scene. An invalid
candidate leaves the live scene unchanged, though unused cook files may
remain. The operation refuses unfinished edits, volume edits on any attached
chart, invalid bindings and more than 524,288 attached cells or 1,024 chunks.
Projected mesh rims extend by up to 0.5 mm in chart coordinates to cover
rounding at separately transformed edges. This is not a guarantee against
arbitrary floating-origin or LOD error.

Select the planet or one of its attached landscapes, choose **Sculpt across
planet → Smooth**, then click or drag across a ridge. Release to commit one
stroke. Undo restores the globe and all attached charts together. Smooth
samples the original radial height at eight points half a brush radius away
and blends halfway toward their mean at full strength. This works across
cube edges and corners. It softens globe relief while preserving local
sculpt offsets, so use the local Terrain V2 brush for isolated patch detail.
Local Terrain V2 details remain separate from the global altitude brush.

Run `JUDAS_CHECK_SMOOTH=1 python3 tests/desktop_planet_stamp.py build/native NEW_DIRECTORY`
inside the storage guard for the four-chart and rotated corner smoothing checks.
A provider stamp can cross a face boundary without creating a replacement
chart. For openings under the surface use the volume tools below.

### Excavate and fill across faces

Select the **planet**, choose **Terrain** and **Excavate**.
Set the radius in metres. Drag across a ridge from outside it, then release.
The bore keeps the altitude of the first hit, measured from the planet
centre. Depth zero cuts at ground level. A positive value digs below it.
A negative value raises the centre, useful for a floor near the entrance
height. **Fill rock** adds solid material with the same controls. Escape
cancels a stroke. Undo or Redo changes the entire stroke at once. Save
the scene after accepting the result.

The editor samples an ordered chain of radial cuts or fills and reserves
all affected native terrain patches, including neighbours across a face
edge or a three-face corner. Each patch carries the same planet-relative
brush centres and sequence numbers for the overlapping part of the stroke.
The terrain mesh and collision use the same volume. The underlying radial
height query still describes the unexcavated shell. Use a collision ray to
find a tunnel roof or floor. Raising, smoothing or grading a conflicting
patch can be refused. A local independent terrain brush cannot detach
a shared rim. Removal or independent streaming of part of a cave is refused.

This version cooks 64 cells per patch edge on a common radial lattice.
Radius must be at least one sample and at most 64 m or one sixteenth
of the radius of the planet, whichever is smaller. The tool checks the
existing active landscape budget (eight scene owners, including unrelated
landscapes), journal, cutout and render budgets before publication.
Shorten a stroke or use a smaller radius if its footprint is too large.
Existing independent patches with different sampling cannot be silently
replaced. There is no whole-planet volume allocation or fluid cave flooding.
The executable example is [the tunnel route](../tests/world02/tunnel.py).

### Planet construction sites

#### Local roads and independent ponds

In a Scene with one planet, choose **View planet** in the viewport or
roll the wheel back to see the globe. With several worlds, select the
intended planet first. Right-drag to orbit, middle-drag to pan over the
surface, and roll forward over a spot to approach it. Double-click bare
ground to land there, or choose **Focus ground** to land under the centre
of the view. Shift + right-drag still looks around in place. Navigation
uses the planet's own radius and rotation, independent of game gravity.
On smaller planets you can still pull back to see a junction and its
approaches while drawing. With a drawing tool active in orbit, the
first click on terrain lands at that point or returns to the open draft.
It leaves the drawing unchanged.

Click a label to visit a visible feature. A plus count groups nearby sites.
**Places** lists the individual features on both hemispheres, excluding
the global sea. Click bare terrain to select its owner. **F** on the planet
frames the whole globe. Its object transform stays fixed at identity.

From orbit, a globe with a Basic ocean shows a map of where the authored
ground is below sea level. It fills in after zooming. The editor samples
640 × 640 points per cube face and keeps one map, shared across camera
angles. Thin inlets can disappear at that scale. Zoom down to judge a
shore or choose a building site. Attached replacement terrain, close views,
Play and exports keep the regular water surface. A map still loading or
unavailable also falls back to that surface.

Choose **Build...** in Scene for a road or junction, water or a foundation.
The first point establishes the local frame. Apply or discard a drawing
before changing tools. If you zoom out while drawing, **Go to draft** or a
click from orbit returns to the drawing without adding a point.
For a foundation, check its size, heading and
optional levelling in the Inspector. Move the outline over ground and
click to place it, or press Escape to cancel. Undo removes the base and
its optional earthwork together.

For numeric placement, select the **planet** and expand **Coordinates**.
Enter latitude and longitude in degrees and choose **View ground**. Latitude
zero, longitude 45 places the camera above the equatorial +Z/+X seam on
the workshop globe. Longitude increases from local +Z towards +X. The
camera now orbits around the ground and moves in local metre axes. This
only changes your view. Play still starts at the scene's authored spawn.
To revisit a road, junction, foundation or pond, select it in the Hierarchy
and press **F** over Scene. The view follows local up, even across hemispheres.
Opening a scene whose first focus is a geographic feature uses the same
orientation. Framing a road uses its controls without starting an edit.

The Inspector shows the **anchor** in latitude and longitude. It marks the
construction frame, which several joined roads can share. Expand **Scene
transform** for the position in metres relative to this scene's origin,
rotation and scale. To move a geographic feature, use its road, water or
foundation controls. Selecting an anchor locks the free transform handles
for the whole selection. Select a child such as a lamp by itself to adjust
its local position.

- **Road** sets a metre frame at the first point. New roads follow
  the curve of the ground. Height, banking and clearance use local up.
  **Grade ground under road → Apply & grade** cuts or fills a blended
  shoulder. On perfectly level ground this reserves the unchanged
  footprint. Reapply grading when adjusting a graded route.
- Choose **Crossroads** or **T-junction**, click to place it, then apply.
  **Start another road or junction** keeps the network frame. Draw
  toward an entrance ring or use **Join nearest end** within 5 m.
  Applying a move or rotation to the junction updates all linked ends
  together. Undo restores all the previous meshes. A route drawn from
  another place can join a first matching entrance on the same planet.
  Both ends of a through road must share one network frame.
- [Connect and extend roads](ROAD_SPLINES.md#connect-and-extend-roads-on-experimental)
  in the same local construction frame. The magnetic rings also work at
  free road ends. A new T can split a level, ungraded stretch.
- Grade the junction and keep overlapping approaches ungraded. Independent
  ground claims cannot share a shoulder. For a water crossing choose the
  start point, enable **Bridge to next point** in the advanced point
  controls and raise both edges at least 25 cm above the waterline.
  This is an authoring clearance check. It does not certify navigable
  space beneath a bridge or allow moving a linked protected span.
- In **Foundation**, choose the dimensions
  and heading. **Level ground beneath base** flattens the footprint
  and blends a 3 m margin. **Place foundation** creates a static
  30 cm thick base. Attach local walls and props as children. Select the
  base to change its **Foundation** coordinates or dimensions, then
  **Update foundation**. Keep the base clear of road decks. **Go to a
  place** remembers its own destination. Visiting another site leaves the
  selected base's coordinates alone. Undo and Redo refresh the open fields.
- **Water** and drag out a **Basic** pond, or trace a convex outline
  with 3–16 points. The waterline is relative to the first point in metres.
  Keep the bottom strictly above the ocean. If the draft meets the sea,
  reduce its depth or discard it and start on higher ground.
  Set depth, apply, then choose **Draw another pond**. For physical water
  choose **Advanced** in that same draft. Turn on Advanced Fluid Dynamics
  in Project Settings first and give the planet a centred radial field.
- Revisit a feature from **Visit a place** or select it directly. Choose
  **Edit water**, drag its centre, then use **More water settings → Move
  or resize outline** to shrink it. **Apply** commits the revision. An
  overlap with another bed or grade leaves the draft open. Undo the
  gesture or move it clear. Scene Undo after Apply restores both the
  object and its ground. Deleting the object releases its contribution.

Each feature stores the scene object ID, its own frame and revision, and
only the ground it claims. Shared sample heights have a single source
even at cube corners. Preview meshes outside the changed area and its
sampling margin can stay resident. Save the scene and keep the project
assets and road sources. The immutable base and local sources are checked
on reopen. A corrupt or detached binding fails validation.

The original tangent road sources reopen in their original frame.
New version 6 road sources keep the projected anchor and radius. An
exponential map projects the deck, markings and collision into the same
curved frame, with a shared metre lattice for interpolation. One mesh
can extend up to a quarter radius from its anchor, within the spline,
mesh and collision cooking budgets. The road profile distances are in
construction metres. They approximate geodesic length off the main
axis. The separate planar graph exporter cannot represent these roads.

Ground editing needs a planet of radius at least 512 m, collision spacing
up to 1 m and a site within 65,536 m of the scene origin. The 0.5 m work
grid includes banks and shoulders and is at most 513 × 513 and one
eighth of the radius in each direction from the work centre. Footprints
can be rejected sooner if the inverse projection folds or the sample
budget is exceeded (1,048,576 candidate visits). Source transport is
currently bounded by the 16 MiB planet descriptor. The page and sample
arrays each have a 32 MiB admission limit. These are separate from the
active collision and fluid budgets.

Keep local beds and grades clear of native projected terrain cutouts.
A legacy final bed cannot share a planet with independent earthworks.
This workflow does not provide long-distance network connections,
cross-domain fluid transfer or an automatic move of live bodies between
physics regions.

#### Travel between settlements

The [Atlas workshop](../tests/world02/README.md#atlas) uses one planet, one
scene and a shared save slot. Its three sites are more than one active
physics chart apart. The travel keys implement a game decision to retire the
local explorer and spawn a new one, once there is actual ground to stand on.
To keep one actor across the trip, your game needs a separate transfer policy.

Geographic road decks, junctions and foundations keep their stable IDs and
immutable shapes. A static proxy only participates when its geographic anchor
is within 8,192 m of the current origin **and** the game enables its collider.
Returning recomputes its position from the original double precision anchor.
The save stores the authored or gameplay switch, including a deliberate
disable while away. It does not bake in an absence caused by distance.
The handles and geometry still occupy memory. This is collision activation,
not disk eviction.

The engine checks these conditions at request and again before committing.
Clear actors from a switching deck first. The safety check uses broadphase
bounds with a one metre margin, so an empty space inside a curved deck's
bounds can also block a shift. Resolve connected joints and retire unrelated
collision bodies, including the old contact ring. Visual children follow
the base. Attaching an independent body or camera takes its own admission.
Use the [JudasJS travel contract](judasjs/planetary-terrain.md#entity-planet-methods)
for collision and view readiness. Regular motion retains multi-frame terrain
refinement, including while a game prepares a distant destination.

#### Projected construction sites

For the existing projected workflow select an attached landscape and choose **Draw road** or
**Draw water**. Start near the world-up pole, the point directly above the
planet centre in world Y. The usable area is a horizontal disc of radius
26 m there, including shoulders and banks. Planet rotation determines which
geographic feature lies under the disc. The provider and every attached
chart on that planet update together. There is no tile pair to choose.

1. Sculpt the globe first. Leave local chart heights equal to the provider
   and avoid volume edits. Keep the pole within 4,096 m of the scene origin.
2. Draw the road, or choose **T-junction** or **Crossroads** and click to place
   it. Follow samples actual relief. Only **Grade ground under road → Apply &
   grade** cuts or fills the ground. Keep bridge spans protected. A baked
   road does not acquire a live geographic attachment if the planet moves.
3. Add one pond or river last. Use the waterline in scene metres. Select
   **Basic** for a prescribed surface and river current. For a physical
   basin enable **Advanced Fluid Dynamics** under Project Settings →
   Experimental, then choose **Advanced** in the same Water Brush.
4. **Apply** changes the bed and body together. Select the water, planet
   or a sibling patch to reopen the recipe. Change depth, footprint or mode
   and apply again. The brush checks the original provider and replaces only
   its final bed patch. Undo restores the water and all ground revisions
   together. Save the scene and keep its Authoring folder.

The site samples the curved provider vertically at 0.5 m intervals and
projects the resulting difference back into a windowed radial patch.
The resulting heights are interpolated, not analytic deck fits. Existing
planet admission limits apply, including the total 262,144 patch samples.
Each earthwork consumes 37,249 samples. Use radius ≥512 m and collision
spacing ≤1 m. A water recipe owns the final provider revision. Undo it
before grading or stamping again. Keep the site free of unrelated bodies.

#### A coastline around the whole planet

Select the **planet**, choose **Water → Ocean**, enter **Sea level**
relative to the planet radius and **Depth** in metres, then **Apply** and
save the scene. Reopen the same ocean with **Edit water**. Move the sea
level or sculpt the shore to change where land emerges. Ocean uses no
outline points, terrain pages or bed stamp. Scene Undo removes the surface
and its swimming volume together. For a small body choose **Pond** instead.

One Basic shell covers all longitudes. The depth sets its lower limit,
including under the land. Choose a depth that covers the intended sea
floor. Depressions and excavations within that band flood even without a
channel to the sea. Sea level must be within half the original radius,
the bottom above the centre and every independent pond bed above the sea.
A conflicting change is rejected. A legacy final projected bed belongs to
the earlier site workflow below.

The surface mesh follows the camera with finer rings at the closest point.
The underwater view and swimming use radial distances. Distant silhouettes
are approximate. The sea has no directional current, wave drive, finite
volume ledger or transfer into a physical grid. Use Advanced ponds for
local fluid interaction. The [ocean check](../tests/world02/ocean.py)
authors the shell, walks from dry ground, crosses a face edge in the water,
dives and resumes from a swimming save in another process.

#### Advanced planetary water

Start on the **planet** itself to place an independent pond at any supported
ground site. Its closed grid is tangent at the first point, with the owner at
bottom centre. Each cell samples local gravity. The water occupies the same
radial terrain used to generate collision, including across a cube edge.
Moving the collision ring never becomes a dam. Set cell size no larger than
depth or bank width and keep gravity within the solver's 26° acceptance cone.
**Edit water** switches between Basic and Advanced without moving the pond.
Apply changes the initial condition. Save the scene to keep it.

A geographic grid starts solving when a movable or query body enters its
world bounds with a two-cell margin. An impulse or accepted source wakes it
for a step. A distant grid keeps its last liquid, gas, velocity and visible
surface, releases the extra solver buffer, and skips elapsed time. No water
is supplied on wake. Use `gridWater.setSimulationSuspended(false)` from
`fixedUpdate` to require continuous simulation. Reapply this game policy
after loading. The full-world save keeps the physical state.

Eight always-resident domains are available for ordinary grids. Independent
geographic ponds use the same **262,144 active cells** across all solving
domains. Overcommit stops the batch before any region advances. Reduce the
simultaneous footprint or increase cell size. All grids, even sleeping ones,
retain query data. Reserve 128 bytes per cell and 4 KiB per owner against the
64 MiB water save limit. This is a conservative storage check. It is separate
from measured RAM, the physical interest set and whole-save limits.
There is no fluid exchange between differently oriented grids.

[The basin route](../tests/world02/basin.py) creates three independent
ponds. Swim through the middle, press **F** for a pulse, leave and return.
It checks both a swimming save and a sleeping save in fresh processes.

For a legacy **projected patch** site use Terrain V2 patches on the same planet. Cover the **whole**
rectangular simulation box, even dry corners outside the initial fill.
The brush finds the patch set automatically. Its coverage test includes
the full height of the grid and can conservatively reject a rotated
footprint close to an edge. Extend coverage, shrink the footprint or
choose Basic. The streamed planet collider alone cannot provide solid
volume during grid creation. Native cutouts require interior tiles on
one cube face. Basic can still shape the provider across a cube corner.

For radial flow place a **Radial** gravity region at the planet centre
relative to the scene origin. Cover the lake and swimmer and check for
earlier overlapping fields. For example, a 1,000 m globe centred at zero
with world origin (0, 1,000, 0) uses scene position (0, −1,000, 0) and
a region radius larger than 1,000 m. The brush leaves gameplay gravity
alone. Advanced rivers start with physical fill. Their stored Basic
current only applies when switching back.

The projected-patch grid is a fixed local box. Its region and cell limits
are separate from the terrain sample count. A rotated independent pond uses
the planet workflow above. Traffic and navigation stitching remain separate. Try [Polar lake](../tests/water_review/README.md#polar-lake)
to swim across four patches.

For the four-chart workflow run
`python3 tools/workspace_storage.py run -- python3 -B tests/desktop_planet_site.py build/native NEW_DIRECTORY`.
Use a fresh directory inside build.

Run the four-chart and rotated cube-corner checks with
`python3 tools/workspace_storage.py run -- python3 -B tests/desktop_planet_stamp.py BUILD NEW_DIRECTORY`.
Set `JUDAS_CHECK_STROKE=1` to exercise dragged height and paint instead of the click control.
Set `JUDAS_CHECK_GLOBE=1` for a stroke through both outer edges and a separate
three-face globe test. Use `JUDAS_CHECK_TEXTURE=1` for the periodic texture
fixture and the same editing, history, save and Play route (requires Pillow).

Bounded volumes and terrain can still be ordinary nearby streamed assets.
The radial height provider remains single-valued. Local Terrain V2 replacement
patches supply the cave geometry and collision described above.

## Representation and precision

For each cube face, with orthonormal axes N, U, V:

```
d(u,v) = normalize(N + u U + v V),   -1 <= u,v <= 1
P(d) = C + Q [ (R + h(d)) d ]
vertex = float(P(d) - tileAnchor)        // subtract in binary64
body/draw position = float(tileAnchor - worldOrigin)
absolute actor position = worldOrigin + double(localActorPosition)
```

C, R, Q, height samples, tile anchors and world origin are binary64. The old
`float(R + centimetres)` operation is absent. Cube-grid coordinates are dyadic
integers, not accumulated float offsets. Planet owner transforms must be root,
identity, unit scale: **the descriptor owns its absolute static frame**. Normal
entity transforms never secretly become double-precision global transforms.

Validated authoring range: radius 1..10^10 m; each absolute centre/origin component
within +/-10^12 m. Absolute double spacing near 10^12 m is approximately 0.122 mm;
micrometre reconstruction measurements at Earth radius/centre zero are not a
promise of micrometre precision at arbitrary astronomical coordinates. Active
physics stays within an 8 km local chart, with explicit checked origin shifts.
No global Earth-sized float collision object is created.

## Data sources

- Analytic reference sphere plus up to 16 authored spectral elevation bands:
  `h(d) += amplitude * sin(dot(R*d, waveRadiansPerMetre))`.
- Up to 64 embedded authored/external raster patches, total <=262144 samples.
  A patch uses a local gnomonic tangent chart, bilinear samples and the compact
  C1 envelope `(1-u*u)^2 * (1-v*v)^2`. Values are **additive elevations**. The
  envelope intentionally fades patch boundaries to zero; this is not a global
  geospatial DEM importer. Patch half-width is measured in that tangent chart.
- Immutable C++ `PlanetSurface::Height` provider seam with explicit conservative
  height and curvature certificates. Providers must be thread-safe, finite and
  prepared; arbitrary disk/network streaming is not performed inside sampling.
  A violated height certificate fails explicitly.

Planet descriptors belong to the root world. Local regions hold nearby content.
Translated region owners cannot relocate an absolute planet component.

The canonical versioned descriptor is `planet.surface` in ordinary scene/prefab
serialization. No parallel terrain asset registry or external service is needed.
Externally supplied data may populate raster arrays or implement the provider.
A planet-wide streamed DEM/image database and cartographic Earth content are
outside this delivered scope.

## Runtime LOD and seams

Six independently addressed cube faces have quadtrees to level 26 (the lab uses
24). Selection uses conservative geometric/source interpolation error projected
into pixels using view altitude, vertical FOV and viewport height, with conservative
horizon culling. Orientation-independent coverage surrounds the camera; a camera
turn does not expose an unloaded hole. Leaves cover each whole face exactly.

A hard leaf/resident budget bounds geometry. Unsatisfied target error is exposed
as `budgetLimited` and `maximumPixelError`; this is **not** a claim that every
possible input can meet 2 pixels under any budget. Band error is bounded by
amplitude/curvature; raster error uses local patch support and a first-order bound
that remains valid at sample derivative discontinuities. Tile spatial bounds use
height variation, not the entire planet's remote maximum height.

All startup leaves are prepared before the first presented terrain frame. Later
refinement installs complete sibling groups; parents remain until replacement.
Children geomorph from the parent's actual piecewise triangle surface, not from
interpolated radii. Coarsening reverses that morph. Frame seconds drive fades.
New children and uncached parents share the planet's `buildsPerFrame`
allowance during camera movement. A jump prepares missing parents over
the reverse morph and keeps all four children until replacement. The
profiler's **Planet tiles built** counter includes both directions.
Initial cover and a changed cutout topology still need a synchronous
complete cover. Sampling limits do not bound GPU uploads or collision
cooking time.

Fine boundary vertices weld to the **coarsest incident leaf's actual triangle**,
including its current morph. The same rule applies across face boundaries and
corners. No runtime skirt hides a collision gap. Render normals use a footprint
appropriate to tile spacing so unresolved centimetre ripples do not alias into
planet-sized lighting noise. Visual tessellation and physical contact resolution
remain separate. A coarse/fine boundary straightens the fine edge; severe budget
exhaustion can still lose detail, and lighting is not an industrial smooth-surface
continuity guarantee.

Each surface revision stores the maximum absolute height of each raster once.
Selection and collision use these same bounds even on an edited lake bed.
A Morton index finds the coarsest owner of each open edge and each corner.
Rendered tiles share vertices within a tile and keep their triangle indices
while morphing. The active surface shares one camera-near mesh origin so
two float transforms cannot round a shared point differently. Each coarse
edge splits at its finer neighbour's actual vertices, including on rotated
cube edges. This prevents subpixel raster cracks. Changing the adjacency
can replace a tile's index buffer. The extra triangles are counted in
`stitchTriangles` and in the total. Their number is bounded by the sum
of the active fine leaf perimeters. Use the
**Planet terrain preparation** profiler scope and its selection, build and
upload counters when assessing camera movement. The upload counter includes
CPU work to resolve the seams. Counts and a 256 MiB conservative CPU/GPU
geometry estimate limit authored configurations.
No per-planet worker threads or unbounded generated-asset cache are introduced.

## Collision, motion and arbitrary gravity

Nearby contact tiles are fixed-resolution, ordinary cooked one-sided triangle
meshes in PhysicsWorld. Their resolution does not change when the camera changes
LOD. Actual mesh contacts, shape-query casts and CharacterMotor sweeps share the existing
solver/query path. No analytic helper floor or terrain-specific motor exists.
Collision normals are geometric; gravity remains an independent field selection.

`preparePlanetCollision` has one explicit spherical physical interest per planet.
The radius must cover its interacting actors. It prepares at most two missing
cooks per call and returns false while preparing. Existing colliders remain until
the complete replacement is ready. Scripts should pause travel/spawn until true.
A budget/cook failure reports an error and retains old support. Requests beyond
the local precision chart reject. The lab uses 0.5 m maximum face-centre spacing,
18 m interest radius and at most 96 collision tiles. Triangle positions still
sample the centimetre height field; this does not promise centimetre horizontal
collision detail everywhere. Features below the authored spacing may alias.

Cold-cook geometry omits unused visual normals/parent-morph calculations, while
retaining identical vertex positions and collision fidelity. Residency is not
planet-wide: callers are responsible for covering all active local bodies.
Long-range/high-speed vehicles require adequate prefetch interest; global CCD
against unresident terrain is not claimed.

## Origins, saves and streaming

The [JudasJS coordinate reference](judasjs/planetary-terrain.md) specifies supported
live-origin components and rejection paths. Shifts commit before fixed scripts,
translate native motion/contact/broadphase history and world anchors, and retain
velocities, sleep and generation-safe handles. Gravity regions are translated in
existing precedence order; RadicalGravity is still ordinary Judas gravity.

Origin-aware region retained records store their capture origin (archive version 7
only when needed). Old versions 1..6 retain their original byte layout. Pending
region transactions and unsupported opaque continuations explicitly block shifts.
Absolute source placement and immutable preparation products are not mutated.

Save slots store the current chart, ordinary body/motor state, full authored
planet descriptor and physical interest. Collision cooks are derived/rebuilt
before physical resumption; visual LOD/GPU buffers are not save data. Derived
tile contacts may generate fresh notifications after cold load: exact callback
or warm-contact continuity for these anonymous generated tiles is not claimed.
An exported package needs only its normal scenes, scripts and assets; it rebuilds
the same tiles offline without accessing the source checkout.

## References

- [Thatcher Ulrich: chunked LOD and geomorphing](https://tulrich.com/geekstuff/chunklod.html).
- [Cesium: conservative horizon culling](https://cesium.com/blog/2013/04/25/horizon-culling/).
- [Cesium: relative-to-eye positioning](https://cesium.com/downloads/cesiumjs/releases/b17/Documentation/czm_modelViewProjectionRelativeToEye.html).

The implementation is original Judas code; these references inform techniques,
not a copied third-party terrain dependency.
