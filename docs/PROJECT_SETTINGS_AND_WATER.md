# Draw a lake, river or coast
<!-- judas-feature: 2.4.0-alpha.1 | Opt-in | Shape lakes, rivers and coasts with Water Brush | #terrain-v2-lake-basic-water -->

Use Basic for authored bounds and current. Choose Advanced for physical displacement and a finite grid budget. Save the terrain and project settings before testing an edit. Inspect banks and swim across a join in Play. A contiguous brush footprint does not automatically connect two independent grids.

Open **File → Project Settings**. Save project settings separately from the scene. Stop and restart Play after policy changes; controls are locked during Play. Unsaved project changes participate in the normal Save/Discard/Cancel workflow.

| Category | Configuration ownership |
| --- | --- |
| General | Name, startup scene, icon |
| Rendering | Visual resource budget; scene lighting/exposure remain scene-owned |
| Physics and gravity | Tags/collision registry; gravity remains authored or scripted |
| Input | Logical actions, axes, vectors and bindings |
| Audio | Groups, gain, mute and pause |
| World and persistence | World manifest, save identity and evolution policy |
| Navigation | Profiles and areas |
| Localization | Locale, catalogs and fonts |
| Water | Independent Basic Water and swimming switches |
| Networking | Explicit game-owned session policy; no automatic listener |
| Experimental | Advanced Fluid Dynamics opt-in, warning and build availability |
| Export | Scene policy, dependency closure and destination |

Use **Draw water** on the planet to add independent Basic ponds at a
local site. Select a projected patch for the world-up Basic or Advanced
pond and river workflow. [Planet construction sites](PLANETARY_TERRAIN.md#planet-construction-sites)
explains patch coverage and radial gravity. The planar workflow below
has separate limits.

## Basic Water

Basic Water's optical tint uses the part of each visible fragment's viewing ray
that crosses a finite water volume. Flat open water seen from shore has a
continuous surface. Visual wave displacement remains independent of the
prescribed volume used for swimming.

`basic-water "true"` and `water-swimming "true"` are defaults. Create a Basic Water component from Create or the Inspector. Configure bounds, colour, waves and current. This is prescribed visual/swimming water: no conserved flow, pressure solver or particle solver is allocated. Disabling swimming leaves the surface visible.

Try [Stillwater](../projects/basic_water_lab/README.md). Its project-owned controls provide movement, pause, Space to swim up and Q to dive.

## Advanced Fluids V2

`advanced-fluid-dynamics "false"` is the default. Every V2 build channel requires explicit project opt-in; the editor asks for confirmation of the performance/limitations warning. Alpha is a build label, not a separate fluid implementation or an execution restriction. Basic Water can coexist on a separate body. Disabling Advanced does not convert a grid. There is no conversion of advanced saves into Basic Water.

The sole advanced backend is [Game Water V2](ADVANCED_FLUIDS_V2.md): a coarse conservative physical grid, finite air reservoirs, MK2 body coupling and a separately reconstructed visual surface. The fluid volume component owns grid dimensions, cell size and initial fill. Retired backend selectors, PBF emitters and reservoir-liquid bakes are not supported.

With advanced simulation disabled, fluid component metadata remains editable but allocates no solver, contributes no advanced force and creates no advanced-fluid region pin. Current policy tests cover default water, dormant authored regions, save staging and export. Existing unsupported region/origin combinations still reject explicitly when enabled.

Use [Water V2 Workshop](../projects/water_v2_workshop/README.md) on Experimental for the accepted physical/presentation workflow. Basic Water remains independent. Coastal exchange is opt-in on authored grids. V2 remains on Experimental; removing the channel restriction does not promote it to main.

## Terrain V2 lake (Basic Water)

Enable Basic Water and swimming in Project Settings. Use a player with
swimming controls, such as the one in Stillwater. Select a planar landscape
and choose **Draw water** and **Pond** in the Inspector. Set the world Y
waterline. Drag from the centre to the shore for a round pond, or click
3–16 corners in order around a convex outline. The blue preview shows
the footprint at that level. Drag the centre to move it or a corner to
reshape it. If the preview turns orange, move the pond or river inside
the orange outline. The Inspector shows the space needed for dry banks
in metres (two terrain cells). On a pair of tiles this margin applies to
the outside edges. A river can cross the shared seam. **More water
settings** includes the target and bank width.

Depth is measured down from the waterline (0.25–50 m). Bank width is the
horizontal distance to full depth, at least one grid cell. Leave room for
a full-depth centre. **Apply** cooks the bed and collider,
creates the flat water surface and swimming volume, and commits one undo
step. Save the scene. Reopen, select the lake, use **Edit water**, then move, resize or change the depth and apply again.
Undo and Redo update the applied outline in the Inspector. Use the brush
for shape changes. Moving the water entity alone does not move the bed.

Keep Authoring/Lakes (original heights and revision recipes), generated
terrain sources and Assets/Terrain with the project. Each revision rebuilds
from the original, so abandoned banks recover. Keep older products for
undo and other scenes. External bed changes can invalidate the recipe.
The player uses cooked assets and scene data without the authoring files.

Scope is one lake on an unparented, unrotated, unit-scale planar landscape
up to 513 × 513 samples without volume edits. Bed and collision follow the
terrain grid, so use finer spacing for tight shore corners. The water
volume follows the polygon down to full depth, including below sloping
banks where terrain blocks the player. Box water stays version 1. Polygon
water uses version 2 and needs an updated reader.

### Basic Water river

Select **Draw water → River** in the Inspector on a clean planar tile.
Click 2–9 centre points from upstream to downstream. Drag to adjust
the bend. The preview shows the centreline and both banks. Set a level
waterline, width, depth, bank width (at most half the width), and
current in metres per second (0–20, zero for still water). Use
**Apply** and save the scene. Select the terrain or any
generated section and use **Edit selected** to change the river.
Keep the same control count after applying. Edit through the brush
rather than moving generated sections. Undo restores the whole revision.

**Automatic beds (Experimental).** Select one landscape, choose **Draw water**
and use Basic or Advanced mode. Draw over shared edges or a four-way corner. Ponds and
rivers use a rectangle covering the starting tile, previous owners and new
banks including the dry rim. Coast extends to the outer edges of the entire
connected rectangle. Check the preview before applying. Only changed beds
and previously owned tiles receive new revisions. Paint stays local.
**Apply** installs the bed meshes, collision and water as one Undo step.
Keep the scene, authoring recipes and dry snapshots together. Reopen from
any affected tile or generated section. Moving water restores vacated beds
and releases those tiles. A tile can belong to only one brush body at a time.

Use matching upright planar grids with equal spacing, base elevation and
shared heights. Fill gaps before drawing. No planet charts, volume edits or
overlapping terrain. Each tile supports up to 513 × 513 samples. The joined
preview allows up to 524,288 cells, 1,024 chunks and 4,097 samples per axis.
Advanced creates one grid across the connected beds. A seam inside that grid
needs no exchange link. The enclosing water box counts against the scene
limit of 262,144 cells across at most eight grids. More tiles do not grant
more cells. If Apply refuses the grid, increase cell size or reduce its
footprint. The previous water and terrain remain in place.

For the four-tile Advanced pond use the desktop command below with
`--advanced` instead of `--water`. For the closed river, run
`JUDAS_GRID_BLOCK=1 python3 tools/workspace_storage.py run -- python3 tests/test_river_grid.py BUILD_DIR NEW_SCRATCH_DIR`.

Run the desktop corner check with
`python3 tools/workspace_storage.py run -- python3 tests/desktop_terrain_block.py BUILD_DIR NEW_SCRATCH_DIR --water`.

**Explicit river pair (Experimental).** To make a compatible pair, select a landscape and use
[**Add neighbouring tile...**](TERRAIN_V2.md#create-and-edit-a-landscape).
Choose **Edit both tiles** or pick a neighbour under **Edit across a seam**.
Choose **Draw river**. Both names appear above the
shape buttons. **More water settings** lets you change targets before Apply.
**Automatic** returns to footprint discovery. Keep the bed and its banks
away from a third tile's edge. Apply refuses changes to those shared
samples. Choose two upright planar tiles sharing a full
edge at equal elevation with matching heights on that edge, identical spacing
and grid dimensions up to 513 × 513 each. If drawing is inactive, choose **Draw water**. Place points
across the edge. Opening from the Create menu waits for **Draw water**.
Apply carves one channel and updates both beds and the water in one Undo.
Save the scene and retain both authoring sources and recipes. Reopen from
either tile or a generated section. Tile membership stays fixed on edit.
Both modes support a **2–9 point spline** (straight or curved), a Y or
two linked joins on one tile or across a matching pair.
Keep the existing control count after Apply. Drag handles to edit the course.
The initial water follows the ordered banks, leaving the shortcut across
the inside of a bend dry. Leave room around both banks and use a cell size
fine enough to resolve the narrowest section. The entire enclosing box counts
toward the grid budget, even where there is no initial water. Choose
**Edit selected → Mode → Advanced (grid)**, set cell size and apply. One
closed grid covers the channel. Both tiles supply terrain solids. There
is no water source or reservoir at the seam, and no transfer between
separate grids. The Basic current is remembered for switching back and
does not propel the simulation. Undo restores both terrain revisions
and the previous water mode together. Save the scene after applying.

For a fork, Advanced traces the outer banks and end caps around every
connected arm. The mouths inside a join are open. One outline seeds one
closed grid, so the wedges between tributaries start dry and each cell
is filled at most once. The bed can reduce the initial quantity. A level
river needs a disturbance to move water. There is no continuous inlet
supply or guaranteed downstream direction. Keep the arms wide enough
for the chosen cell size. A very coarse grid can pinch off a narrow join.

Run `python3 tools/workspace_storage.py run -- python3 tests/test_river_grid.py BUILD_DIR NEW_SCRATCH_DIR`
for a closed two-tile impulse, swim, mode reversal and cold restore test.
Set `JUDAS_GRID_BEND=1` with a fresh output directory for the curved case.
The latter checks a pulse against still conditions with the swimmer on land,
then swims across the seam separately. Run with `JUDAS_GRID_FORK=y` or
`JUDAS_GRID_FORK=net` instead to pulse each inlet independently against
a quiet control, check the outlet and dry banks, then swim across the seam.

Run `python3 tools/workspace_storage.py run -- python3 tests/test_river_pair.py BUILD_DIR NEW_SCRATCH_DIR`
for the desktop crossing check.

**Y junction (Experimental).** Before placing river points choose **River layout → Y junction
(two inlets)**. Place two upstream ends, the shared join and the downstream
end. Try X/Z coordinates (-20,20), (20,20), (0,0), (0,-24) with a 12 m width
and 3 m bank on a centred 64 m square. Drag the third handle to move the
join. Apply updates the entire bed and all four connected patches. Save the
scene. Edit selected on any section or owning tile recovers the four handles.

Use one or two matching tiles. Each straight arm must exceed one width.
Spread inlets by at least 60 degrees, with each incoming direction within
about 66 degrees of downstream. Avoid collinear arms. In Basic, the flow turns smoothly
over half a width measured perpendicular to each inlet mouth, then uses the
outlet current through the centre. Speed may dip during the turn. This is
prescribed level water. There is no downhill simulation, discharge summation,
split flow or Advanced exchange. The topology is fixed
after Apply. Blended inlets use Basic Water encoding v3 and require a current
player. Other water retains its existing encoding.

Run the crossing test above twice with separate scratch directories and
`JUDAS_RIVER_INLET=-1` and `JUDAS_RIVER_INLET=1` to test both approaches.

**Linked joins (Experimental).** Before placing points choose
**River layout → Linked joins (three inlets)**. Click in this order on the
water plane. These example X/Z positions fit two 64 m tiles centred at
(0,32) and (0,-32), with width 10 m, bank 2 m, depth 3 m and current 5 m/s.

| Handle | X/Z | Connection |
|---|---|---|
| First inlet | -24, 22 | First join |
| Second inlet | -2, 32 | First join |
| First join | -8, 14 | Second join |
| Second join | 0, 0 | Outlet |
| Third inlet | 20, 10 | Second join |
| Outlet | 0, -38 | Downstream end |

Each join has one shared handle. Dragging it reconnects every attached
arm. The third inlet only crosses the second join. Apply and Undo cover
both beds and all seven sections together. Save the scene and reopen via
**Edit selected**. Keep both authoring recipes. The same width, bank,
level and Basic speed apply throughout. The Y angle and length limits apply at
both joins. Leave room for the connecting arm to finish turning before the
next join. Crossings, loops, additional joins and branching outflows are
unsupported. Run the crossing test with `JUDAS_RIVER_INLET=2`, `3` and
`4` respectively for the three starts, using a fresh directory each time.

The river replaces the one-lake allocation on that landscape. A single spline uses
three straight reaches per Catmull–Rom span. In Basic each supplies a constant
tangent velocity through `world.fluidSample`; the character controller
must respond to that velocity. Stillwater does. This is a flat prescribed
current without downhill flow simulation or rigid-body forces.
Tight folds and self-crossings are rejected. Allow space for the banks.

For a crossing, author and grade the road first. Mark **Protect span to
next point (bridge)** across the channel. Keep the deck above the player
and the banks clear of the approaches. The brush cuts terrain underneath
and leaves the road mesh and collision asset alone. It does not design
supports or guarantee headroom. Regrading the landscape after carving
can invalidate the brush recipe.

Run the editor and relocated-player crossing regression with
`JUDAS_TEST_RIVER=1 python3 tests/test_lake_editor.py BUILD_DIR NEW_SCRATCH_DIR`
through the workspace storage wrapper. Omit the variable for the lake.

### Basic coastline

On the landscape, choose **Draw water → Coast** and the sea-facing
tile edge. For −Z or +Z draw across X. For −X or +X draw across Z.
Place 2–16 points in either order, at least one cell apart along that
axis. The end points extend to the two side boundaries. The short
blue lines point offshore. Water fills to the outer edge of the connected block.
The outline can bend into bays but cannot double back.

Set **Waterline Y** and **Depth** in metres. Bank width is the distance
along the sea axis to full depth. Leave that much room offshore and
two cells inland for the dry transition back to the original terrain.
Under **More water settings**, set **Wading shelf (m)** to spread the
first 40 cm of descent (or a quarter of the depth, whichever is smaller)
over the inner part of the bank. For example, try a 2.5 m shelf inside
a 7 m bank at 2.4 m depth. Leave at least one terrain cell for each
slope. Zero retains the straight slope. The shelf shapes real terrain
in both modes. Character size, controls and water depth determine when
a player can swim.

Choose **Apply**, then save. Select any coastal section
or its landscape and use **Edit selected** after reopening. Move the
line or change the waterline, depth, width or sea side with the same
point count. Undo/redo includes both the beach and the water sections.

The beach can span a rectangular block of matching planar terrain.
Water ends at that boundary. Basic keeps a fixed level. Advanced uses
one finite grid and the selected sea edge. Beach collision is sampled
at terrain resolution. The grid has its own resolution and cell budget.
Use the same regression command as for the river with
`JUDAS_TEST_COAST=1` instead of `JUDAS_TEST_RIVER=1`.

### Switching a Water Brush body

Enable **Advanced Fluid Dynamics** in Project Settings, confirm the experimental
warning and keep Basic Water enabled for switching back. Select the existing
body and choose **Edit water**, or open **Draw water** on its landscape.
Choose **Basic** or **Advanced** above the water settings, then **Apply**. Save the scene. Switch before Play, never mid-step.
Older brush recipes start in Basic. This is scene authoring, not conversion of
live simulation or saves. Preserve Authoring/Lakes alongside generated terrain.

The body keeps its first entity ID, controls, style, depth, bed source, bank
and Basic river current. Advanced owns one grid. Other generated section
entities retain IDs for undo and reversal with no active water components.
Switching back restores Basic patches and removes the grid. Basic uses
prescribed immersion and flow. Advanced starts at rest, samples terrain
solids, seeds only inside the drawn footprint and then simulates freely.
The river current setting does not drive a grid. Scene view previews the
initial footprint. Play shows the simulated surface at grid resolution.

**Headwater release (Experimental).** Select **River → Advanced** and
keep **Single spline**. Draw from the inlet towards the outlet, enable
**Headwater release** and set **Bed fall (m)**. The blue preview shows
the initial pool along the first third of the sampled centreline. Amber
banks descend over the other two thirds. The inlet level and depth set
the upstream bed, and fall lowers the downstream bed by 0–50 metres.
Apply reshapes the whole bed. The grid extends down in whole cells and
the upstream pool must fit the bank plus at least one cell. Keep bends
wide enough for the chosen resolution. Terrain sampling can limit the
actual depth, especially near the banks, or trap water in hollows.

Play starts with a finite release under the scene's gravity. The flow
can stop, back up or reverse. Zero fall is a level bed with the same
partial fill. Switch to Basic to level the bed and use prescribed current.
Switching back to Advanced recalls the fall. Branches use their original
level fill. Brush grids have irregular initial outlines and cannot use
the rectangular tank exchange faces. Use a low receiving basin inside
the same domain or account for transfers explicitly in a game script.
Try [Water Review](../tests/water_review/README.md) to lift a gate and
watch the front travel around a bend. The four-tile editor check uses
`tests/desktop_terrain_block.py BUILD_DIR NEW_OUTPUT --release`.

For a small bounded source/drain example, see
[Finite River](../projects/terrain_river_demo/README.md). Its script uses
`GridWater.changeVolume` receipts to move actual accepted water through a
capacity-limited holding tank. It does not prescribe a current or add an
infinite source. The separate `terrain-river-flow` native gate checks the
project's real brush recipe, its finite ledger, float and cold continuation.

Choose cells from 0.05 to 10 metres, at most the depth and bank width.
The enclosing X/Z spans round up to whole cells. Vertical coverage includes
one extra air layer. Apply checks the 262144-cell scene budget, eight-grid
limit and conservative domain overlap before cooking. Separate rotated
grids may require additional clearance. The brush rejects other parented
grids. These limits do not guarantee a particular frame rate.

Only coastlines select a sea edge. The outside row on that face exchanges
water with a fixed-level reservoir, relaxing toward the authoring level at
4 per second. Atmospheric capacity limits intake. Accepted volume appears
in addedQuantity and removedQuantity. An authoritative script can opt in to a
[game-controlled sea level](judasjs/water.md#queries-and-sources) on that same
boundary. This edge never connects two tanks. It has no automatic tides or
absorbing wave boundary. For closed transfers use the separate finite tank links.

Run `python3 -B tools/workspace_storage.py run -- python3 -B tests/test_water_coast.py BUILD_DIR NEW_SCRATCH_DIR`
to compare a rising and falling coast with driven and quiet inland tanks.
This checks signed volume receipts, wetting, float response and cold reload.

Run `python3 -B tools/workspace_storage.py run -- python3 -B tests/test_water_modes.py BUILD_DIR NEW_SCRATCH_DIR`
for the native desktop crossing between modes, separate mixed scene and
matched standalone profiles. Existing scenes with no grid footprint retain
height-only fill and closed boundaries. Older engines cannot read new
fluid-volume.shore records.

### Connect finite tanks (Experimental)

Enable Advanced Fluid Dynamics and use two stationary rectangular grid volumes.
Try two 15 × 10 × 20 grids at 0.4 m spacing with bottom centres (-3,0,0)
and (3,0,0), uniform downward gravity, unit scale and identical density.
Set initial fill heights to 2.4 and 2.0 m. In each grid's Inspector enable
**Connect tank faces** and tick **+X** on the left and **-X** on the
right. Save the scene and press Play. The high side
should drain into the low side and a wave pushed back from the low side can reverse the flow.
Disable on both to isolate them again. No transfer is inferred from proximity.

A network uses the existing scene budget of eight grids and 262144 cells
in total. Each selected local X or Z face must touch exactly one opposite
selected face. Match the full face dimensions, cell size, orientation,
density and reference gravity. Tanks can differ in length along a link.
An unselected face stays closed, even when another tank touches it.

For a T, use four 10 × 10 × 10 tanks with 0.4 m cells. Start with just
the first three for a chain. Omit +Z on the centre until you add the spur.

| Bottom centre (m) | Open faces | Initial fill (m) |
|---|---|---|
| (-4,0,-2) | +X | 2 |
| (0,0,-2) | -X, +X, +Z | 2.4 |
| (4,0,-2) | -X | 2 |
| (0,0,2) | -Z | 2 |

The original **Connect adjacent tanks** X pair remains available on scenes
saved with it. To convert, disable that option on both and choose reciprocal
faces. Series and branches use the same model. There are no Y links. Avoid rotated
relative frames, missing partner, shoreline outline or coastal reservoir.
Keep all grids in uniform gravity. A spatial gravity field, paused owner
or unavailable partner stops only the affected links. Linked tanks stay active even if
idle suspension was requested. Leave the seam clear. A solid occupying
a sampled boundary cell closes that entire vertical strip. Sub-cell barriers
can be missed, so use resolved geometry. Independent surface meshes may show
a visual step during transfer.

Each grid solves its own interior pressure and motion. After both advance,
a vented spill model uses the difference in local column depths, donor
velocity and available atmospheric space in each matching layer. A single
bounded amount leaves one cell and enters its neighbour. All proposals
use the same pre-transfer state. A corner has at most two neighbours and
reserves at most half of its water or free space for each. Newly received
water cannot be forwarded during this exchange. The receiver mixes
in the incoming velocity before its next pressure solve. This dissipative
model does not solve a common pressure field, guarantee exact momentum
conservation or simulate a submerged pipe between pressurised tanks.

Read both owners' `gridWater.state.quantity` in m³. Internal transfers cancel
across the pair and do not count as added or removed water. Full-world saves
include the signed balances and existing flow state. Older saves with
unlinked tanks remain readable. Older players cannot use the new
`fluid-volume.finite-link` scene field or version 3 water balances. The new optional `fluid-volume.faces` mask
uses +X = 1, -X = 2, +Z = 4 and -Z = 8. Use a current editor and player.
Run `python3 tools/workspace_storage.py run -- python3 -B tests/test_water_exchange.py BUILD_DIR NEW_SCRATCH_DIR`
on a desktop graphics session for the pool crossing and cold restart.
Set `JUDAS_TANK_NETWORK=chain` or `JUDAS_TANK_NETWORK=branch` with a new
output directory for the three- or four-tank checks. The chain starts
with a descending fill gradient and the T has one higher central donor.

The focused `game-water-chain-wave` native regression starts three equal-level
reciprocal-face grids and compares a two-cycle `driveWave` in the first grid
with an undriven control and a single physical impulse. The impulse has the
same momentum as one positive half-cycle, not the same time profile. It checks
receiving-grid surface differences away from the float, its buoyant response,
per-grid transfer balances and the network's finite air and water ledgers.
In this bounded fixture the nearest receiving probe crosses a 0.1 mm difference
threshold before both farther probes; the two farther probes need not cross in
distance order. The impulse and periodic response are not interchangeable,
and this is not a common-pressure solution or a general ocean qualification.

For the process-cold continuation, run the target twice in separate processes
with the same fresh scratch directory:

```
judas_game_water_chain_wave_tests --chain-write SCRATCH_DIR
judas_game_water_chain_wave_tests --chain-read SCRATCH_DIR
```

The saved nonzero script phase, receiving heights, float transform/velocity,
per-grid volumes/transfers and total air are compared with the uninterrupted
run. The no-argument registered test runs the forward controls only.
