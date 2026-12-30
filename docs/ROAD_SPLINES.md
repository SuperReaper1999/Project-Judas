# Draw roads, join approaches and lay rails
<!-- judas-feature: 2.6.0-alpha.1 | Opt-in | Grade adjacent tiles, lift a road or move a linked junction | #fit-a-route-to-a-landscape -->
<!-- judas-feature: 2.4.0-alpha.1 | Opt-in | Draw roads, junctions and railways -->

Choose a straight segment to verify width and height before adding a bend. Use a junction for intersecting approaches. Check generated surfaces, terrain clearance and wheel support after applying. Two visible endpoints in the same location do not establish a connected route.

In a saved scene, select the landscape and click **Draw road**. Pick **Road**,
**T-junction**, **Crossroads** or **Roundabout** beside the Scene. **View from
above** frames the selected ground. Click to add points along a road or place
a whole junction. Drag a handle to change the shape. If you opened
**Create → Road spline** instead, choose **Draw road** to start. New routes default to
**Follow landscape**. Select an eligible landscape before starting, or
the tool picks the only eligible connected block for a new route on Experimental.
For separate blocks choose a starting **Landscape**. Clicks and drags use the first visible heightfield crossing
along the cursor ray plus clearance. Off-tile clicks and volume edits are
rejected. Publish pending sculpting first. With no eligible landscape,
or with Follow landscape off, placement uses **New point height (m)**.
Manual XYZ edits and inserted midpoints remain under your control.
Loaded routes default to manual placement. Junctions and protected spans
keep their own height rules. Select the earlier point of a segment to insert a midpoint.
Use Remove point to delete it. The tinted footprint previews the bend through the ground. It does not guarantee clearance. Choose asphalt
and paint materials or use the supplied defaults.

**Apply road** builds a static mesh and continuous triangle collider.
Save the scene before closing. Escape pauses drawing and retains your draft. Select the road root
and use **Edit road**, change the draft and press **Apply road** to revise it. Undo and redo
switch revisions. Only applied edits survive a scene save. Keep the complete
Assets/Roads folders including metadata and .roadsource files with the project.
Earlier revisions can still be referenced by other scenes.

Use 2–256 points and a 2–32 m base width. Keep the root unparented with identity
rotation and scale. Avoid overlapping bends and coplanar ground colliders.
Grading always needs an explicit choice. The player loads baked
assets and does no spline sampling.

Run the desktop integration check with a built editor and exporter using
`python3 -Bu tools/workspace_storage.py run -- python3 -B tests/test_road_editor.py build/native /tmp/new-road-run`.
Supply a fresh scratch path. The test automates document edits and drives
a copy of Vehicle V2 Workshop with steering and throttle inputs.

To draw a local bend across a cube seam select the planet, then **Draw road**. See [Planet construction sites](PLANETARY_TERRAIN.md#planet-construction-sites). The planar workflow below has separate limits.
New planetary approaches share a curved frame with their junction.
Finish on an entrance ring or use **Join nearest end**. Keep graded shoulders
separate. A protected bridge checks the waterline at the banked edges.
The automated Ridge drive in `tests/world02/ridge.py` uses a moved
four-way junction at latitude 45°, longitude 0°. It compares live tyre
contact, foundation ray hits and origin shifts with a cold game load.

## Profiles and construction

Choose Single lane, Two lanes, Highway (four lanes), Pavement or Railway.
Set the cross-section before adjusting width and repeat spacing. Pavement
each side adds raised walking surfaces and vertical kerb faces to collision.
For a standalone path choose Pavement and leave side width at zero.
Use Project profiles to save a named .roadprofile in Assets/RoadProfiles.
Loading a copy leaves the current points in place. Applied roads remember
their settings independently. Existing version 1 roads upgrade on Apply.

Select a point to vary width and bank in degrees. Positive bank lifts the
right edge. For a loop use at least three distinct points without repeating
the first. Use extra points around tight corners. Keep highways at least
8 m wide and railway beds at least 2.5 m wide throughout.

Repeat mesh uses an indexed static mesh in metres, pivot on the route,
local Y up, local -Z forward, and one material override. Offset is lateral.
Rails use procedural sleepers unless a repeat mesh replaces them. Closed
loops spread a whole number evenly around the perimeter. Props, sleepers
and rails are visual only. Collision follows the bed and any kerbs.
Each route allows 8192 copies, 500000 repeated vertices and 1500000 repeated
indices. Apply again after changing the model. Split large routes manually.
Preview shows section outlines and rails. Apply to see the finished models.

For the multi-profile Workshop check set JUDAS_TEST_ROAD_PROFILES=1 in
the integration command above. Geometry checks also run separately with
`c++ -std=c++20 -Isrc tests/RoadProfileTests.cpp -o /tmp/road-profiles && /tmp/road-profiles`.

## Fit a route to a landscape

Following only sets point heights. Terrain can still cross a wide road
or a long span between points. Lift the draft for clearance or explicitly
grade the bed. Creating a road alone never cuts or fills a landscape.
For a second tile, select the first landscape and choose
[**Add neighbouring tile...**](TERRAIN_V2.md#create-and-edit-a-landscape)
before drawing the road.

1. Publish any sculpting changes first. In **Create → Road spline**, draw
   a route or edit an existing one. Check the named landscape, then expand
   **Advanced road settings → Snap and grade terrain**. The tool uses the last published native surface.
2. Choose **Snap selected** or **Snap all** to move control points to the
   surface plus clearance. This changes the draft only. For bridges and
   elevated crossings tick **Bridge to next point** under **Point, bank and bridge** on the starting
   point. Both endpoints skip snapping. The orange centre line identifies
   protected spans. A bridge needs its own authored structure.
3. Adjust heights, width and banking. **Clearance** lowers the bed below
   the road (default 8 cm). **Blend** fades to the existing height over
   0–20 m (default 3 m) beyond a one-sample edge margin. Green lines are
   nominal shoulder guides. Tick **Grade ground under road** and choose
   **Apply & grade** to cut and fill the tile. Plain **Apply road** leaves
   terrain alone. Save the scene to keep the result.

Scene Undo/Redo switches the road and landscape together. Grading forks
the target into a new Authoring/grade-*.judasterrain2 and Assets/Terrain
revision. Keep the original files. Grading again starts from the currently
assigned tile, so undo first to replace an earlier cut. The normal terrain
editor can edit the copy. Surface weights and excavation operations are
retained. Samples near volume edits and protected spans stay untouched.
Check those boundaries manually, especially on coarse grids or tight banks.

A standalone upright, unscaled planar root tile supports translation and yaw.
Standalone grading clips at outer edges. Grading runs synchronously on Apply. Each tile can have up to 513 × 513 samples. The operation shares one
budget of 16 million candidate visits.

### Lift a road over a hill

After a point or width change, an amber footprint means the road cuts
into the terrain or the clearance check could not run. Read the reason
above the controls. The preview checks the collision deck when the gesture
ends. Grading remains a separate choice.

Under **Snap and grade terrain**, set **Clearance (m)**. Choose
**Lift clear of ground** above the advanced settings. Inspect the raised outline and the reported
minimum vertical gap after lifting. The amber warning reports penetration.
Undo to reject the draft change, or use **Apply road** and save. Recheck after changing the route or terrain.

Lift raises every control by the same amount so the shape, banking and
relative elevations stay intact. It never lowers points or edits terrain.
A single high spot can leave the rest elevated. Use grading instead if you
want the ground to meet the road. The check covers all contact triangles,
including the rail bed, pavement and kerbs. Decorative props, sleepers,
overhead obstacles and visual terrain LOD differences are outside this check.

Select a starting landscape in a compatible block below. The whole footprint must fit. The same check covers level T, crossroads
and roundabout pieces. Volume edits, forks, railway switches, protected spans
and approaches linked at an end prevent lifting. Split off an approach
to keep a bridge fixed. Each pass checks up to one million triangle-cell
pairs. A second pass verifies the rounded draft before accepting a lift.

Use `JUDAS_TEST_ROAD_LIFT=1` for the banked two-tile Workshop drive.
Run `tests/RoadClearanceTests.cpp` like the isolated grading test below.

### Cross a shared edge

On Experimental, select **one** landscape and choose **Draw road**.
Follow, Snap, Lift and the grading preview use the same connected terrain.
Use **View from above** to frame it. Draw the bend, or place a T-junction,
crossroads or roundabout. Check **Grade ground under road** only if you
want to cut and fill. Choose **Apply & grade**, then save the scene.
An ordinary Apply keeps the ground unchanged.

A connected block must be rectangular, including a single row. Use visible
unrotated planar roots with collision, identical sample dimensions and spacing,
unit scale, matching edge heights and the same base elevation. Two 65 × 65
grids at 1 m spacing have centres 64 m apart. The whole preview must fit
524,288 cells, 1,024 chunks and 4,097 samples per axis. Heights use the
intersection of the tiles' limits. Each owner keeps its paint and edits.
Keep the road deck within the block. Junctions also require room for the
shoulder and a sample margin, and cannot grade a block with volume edits.
Finish grading before shaping water beds. Only tiles with changed heights
receive new revisions. The road and these references switch in one scene
Undo/Redo. Failed cooks may leave unused files, never a partially applied scene.

To restrict work to a pair, **Edit both tiles** or **Edit across a seam**
still works. **Grade both tiles** requires changes on both and protects
edges shared with unselected tiles. Choose **Advanced road settings →
Second tile → Automatic** to return to connected scope. After reopening
a saved road choose a starting landscape again before grading.

Run the desktop UI checks with
`python3 -B tools/workspace_storage.py run -- python3 -B tests/desktop_terrain_block.py build/native build/road-block --roads`.
Use `JUDAS_TEST_ROAD_BLOCK=1` with the Workshop test above for the automatic
three-tile grade, saved seams and relocated drive.

Use `JUDAS_TEST_ROAD_PAIR=1` with the Workshop test above for the two-tile
drive, saved seam, road edit and paired history checks.

Use JUDAS_TEST_ROAD_TERRAIN=1 with the Workshop test above for the graded
drive. Run the isolated checks with
`c++ -std=c++20 -Isrc tests/RoadGradingTests.cpp -o /tmp/road-grade && /tmp/road-grade`.

## Connect and extend roads on Experimental

With **Snap connections** on, point at a free end ring. Green means the
section looks compatible. Aim anywhere across the lane for a T preview. Orange indicates a blocked connection. Hover checks the actual approach and shows the
suggested action or the reason it is blocked. Click the ring while drawing,
start from it, or drag a loose endpoint there and release. Apply confirms
the preview. Turn off snapping to pass a road without connecting.

- To keep drawing from an existing road, select it, choose **Edit road**,
  enable drawing and click either free end to extend it. You can also choose **Extend road from start**
  or **Extend road from end**. Drag a point to reshape a bend.
- To make a circuit, draw at least three points and click the first
  point again, or choose **Close loop** with both ends free. Use **Open
  loop** to edit the two ends independently.
- To join separate roads, match their section, end width and pavement.
  Leave room to approach from outside each end. Each road keeps its own
  identity and materials. The tip matches the target bank and direction,
  with a lead control on each side. Move either joined endpoint in the
  spline tool and Apply to update its neighbour too. To separate them,
  select the point, **Disconnect selected end** and Apply. The geometry
  stays in place until edited.
- For a T, finish on the straight part of a through-road, or start
  there and click out to one side. The preview shows the real footprint.
  Apply replaces that part of the road with a junction and three joined
  approaches. The first half retains the original road ID. Use a level,
  open two-lane road 5–12 m wide with a constant section near the T,
  without pavement, repeated models or bridges. Allow 1.2 road widths
  plus at least 1 m on each side, clear of other alignment handles.
  The side road needs that much room too. A steep, banked or tight
  bend can require a different location. Use an explicit **Crossroads**
  for a four-way connection.

On planar terrain choose **Grade ground under road** before applying
to cut and fill the changed pieces in the same edit. The deck takes
precedence over nearby shoulders. Connected tiles share their rim
samples. Check clearance in Scene. Existing cuts outside the edited
footprint remain until you reshape the landscape. On a planet, independently
owned shoulders still cannot overlap. Split an ungraded road there.
A nearby road can only join in a compatible construction frame.
As with junctions, keep connected objects at their baked transforms.

Undo before Apply acts on the draft. After Apply a single scene Undo
restores the changed roads, colliders and terrain. Save the scene to keep
the network. The desktop regression uses the Workshop car, two tiles,
a T, an end join and a loop. It probes the width of all four connections
on both sides and drives the through route in Editor Play and a moved
standalone export.

```sh
python3 -B tools/workspace_storage.py run -- python3 -B tests/desktop_road_connections.py build/native build/road-connections
```

## Junctions and route networks

Choose **Draw road** on a landscape. Select a junction shape and click once
to place its centre, or press and drag to aim it. Drag the centre to move
the entire junction. Drag its second handle to turn or resize it. The arrows
mark connection points. **Apply junction** leaves the ground alone. Grading
also works for a level T, crossroads or roundabout on planar ground without
volume edits. It preserves the raised island and kerb. Grade new approaches
when you draw them. The full **Layout** list in **Advanced road settings** includes
merges, splits and rail switches.

After applying a junction, use **Start another road or junction** to draw
an approach. Look for the entrance ring and the join preview.

- T-junction and crossroads use a two-lane section. The extra T arm goes
  right looking from the centre toward the heading handle.
- Roundabouts have a raised central island and four arms. The exported
  movements run counterclockwise as viewed from above with forward up.
- A single lane splits into two or merges from two. Arrows mark travel.
- A railway switch has a through track and a diverging branch. Both paths
  connect to the stem. Rails and sleepers are visual, with collision on
  the ballast. This is static turnout geometry and route data. It does
  not operate switch blades, signals or trains.

The roundabout driving fixture authors the existing layout in the editor,
then drives the Vehicles Workshop car from the south mouth to the east
and north mouths in a native export. It steers from the exported movement
points and checks all four wheel contacts, positive wheel loads above
2 m/s, island clearance and continuation from a save made on the ring.
Run it from a desktop display
session with OpenGL, Vulkan and Python with Pillow, using a fresh output
path. The fixture covers the ring and its built-in arms.

```sh
python3 tools/workspace_storage.py run -- python3 -B tests/test_road_roundabout.py build/native .cache/roundabout-check
```

Open the generated `.cache/roundabout-check/source-away/Vehicle_V2_Workshop.judasproj`
and press **Play** to try the fixture. Use **W / S / A / D** and **Space**
to drive manually. Press **1** or **2** immediately after Play for the
automated east or north run. The test harness selects those routes at
startup and saves on the ring.

To connect, draw a matching open spline with its endpoint within 5 m of a
junction arrow. Choose the same section and end width. Select the endpoint,
click **Join nearest end** if the ring hasn't already snapped, then Apply. The command levels the
end bank and inserts a dedicated alignment handle just inside the approach.
Leave at least 1 m of straight run outside the junction. The Inspector lists
the junction and port for each joined end. A nearby unjoined road stays
independent, even if it touches the mouth.

### Move or turn a connected junction

Select the junction, choose **Edit road**, then edit its centre and heading
handles in the spline tool. Keep them level. **Apply junction** rebuilds the
junction and each explicitly connected approach. The endpoint and its
adjacent alignment handle follow the same port, keeping the lead length.
Other controls stay fixed. Use scene Undo/Redo for the entire change and
save the scene. Choose grading explicitly to reshape planar ground beneath
the changed pieces. Use the spline handles for this workflow. Generic Transform edits
bypass the spline operation and can invalidate a connection.

A joined route stores the scene object ID, layout and port ordinal per end
in its road source. Junction links use version 5 or 6. Version 7 also
records reciprocal road ends and preserves explicit disconnection. Earlier
recipes still load with their original geometry. Rejoin legacy ends explicitly to enable following. A port takes
one approach. Tied mouths, mismatched profiles, missing sources, protected
approaches and bends too tight to cook require correction before moving.
Cook failures can leave unreferenced asset revisions. The scene changes
only when all required revisions are ready.

To detach, select the linked endpoint, **Disconnect selected end** and
Apply. This keeps the geometry and alignment point. Delete a junction only
after disconnecting its approaches. Deleting first leaves the approach meshes
intact with unresolved links. Undo the deletion or disconnect those ends
before reapplying or exporting a network. A normal game export consumes
baked meshes and colliders only. Crossing existing splines does not cut them.

**Export applied network** writes a JSON snapshot under Authoring/RoadNetworks.
Export again after changing the scene. Each piece records its scene object
and mesh IDs, ports and directed movement polylines in scene coordinates.
A junction mouth needs an explicit link and coincident compatible ports
with opposite tangents. Legacy unbound spline pairs can still match geometrically.
Direct connections check both object IDs and end identities. Each
pair can be crossed when the movement directions allow it. The graph is
authoring data for future navigation, not a runtime traffic controller.

The [Railway Turnout Workshop](../projects/railway_turnout_workshop/README.md)
uses one exported turnout node in a game script. Its kinematic trolley
follows the authored movement polylines. The player selects an exit, with
the switch locked while the trolley is in transit. A save can resume the
chosen trip partway along its path.

For the junction Workshop integration check use JUDAS_TEST_ROAD_NETWORK=1
with the test command above, without either of the profile or grading flags.
Add `JUDAS_TEST_ROAD_RECONNECT=1` to exercise moving a T-junction with
three explicitly connected approaches, an independent nearby spline,
rejected edits, scene history and deletion recovery.
The last two cameras inspect the network and switch after the timed drive.
For an isolated topology check against the built native collision cooker run

```sh
c++ -std=c++20 -Isrc tests/RoadJunctionTests.cpp -o /tmp/road-junctions \
  -Lbuild/native -Wl,--gc-sections -ljudas_native_engine \
  -ljudas_model_import -ljudas_meshoptimizer -ljudas_materials -ljudas_jobs -lz -lpthread
/tmp/road-junctions
```

## Runtime bend check

For gameplay creation see [Terrain.setRoad](judasjs/terrain.md#gameplay-roads).
It shares the two-lane sweep and triangle cook with editor roads. The script
owns its list of controls. Editing this list does not edit an authored spline.
With matching desktop tools, run
`python3 tools/workspace_storage.py run -- python3 -B tests/test_runtime_road.py build/native build/road-check`
using a new output path. The Vehicles Workshop driver first gets a short
straight, then a bend before throttle. Three invalid replacements must leave
the new support intact. The test compares cold continuation to uninterrupted
driving and checks that the project Assets tree is unchanged.

For explicit gameplay cut/fill, see [road grading](judasjs/terrain.md#explicit-road-grading).
Run the same desktop test command with `tests/test_runtime_grade.py` and
a new output directory. The car starts on a single graded tile and drives
across a second after a script extends the road. The test samples the bed
separately from road collision and compares the drive after a cold reload.

For gameplay slopes and banking see [runtime grading](judasjs/terrain.md#explicit-road-grading). Run `python3 tests/test_runtime_grade.py build/native build/new-proof --banked` with a fresh output path to exercise the two-tile drive and cold restore.

### Gameplay T junction

See [runtime T junction](judasjs/terrain.md#runtime-t-junction) for the
five-point recipe. The game owns all three arms as one assembly. Use Pillow,
fresh output directories and matching `judas_editor` and `judas_export` tools
from a [Vulkan-enabled Linux build](VULKAN_INTEGRATION.md#build-and-run). Each
command exercises OpenGL and Vulkan at 1280×720 and 1920×1080 in editor Play
and in the relocated native export.

```sh
python3 tools/workspace_storage.py run -- python3 -B tests/test_runtime_tee.py build/native build/tee-left --turn left
python3 tools/workspace_storage.py run -- python3 -B tests/test_runtime_tee.py build/native build/tee-right --turn right
python3 tools/workspace_storage.py run -- python3 -B tests/test_runtime_tee.py build/native build/tee-through
python3 tools/workspace_storage.py run -- python3 -B tests/test_runtime_tee.py build/native build/tee-branch --stem
```

The turn cases approach through the stem, steer through the centre and drive
past the selected arm's mouth. They require all four wheels to report contact
with the runtime deck on every fixed tick from approach through departure.
Each cold export resumes a pre-turn save with the moved geometry and compares
its remaining drive against the uninterrupted run. The other two commands
exercise straight-through driving and braking from the stem. The stem test
also follows the distant crossbar for 24 consecutive frames to catch paint
flashing on and off as it moves through the pixel grid.

Built-in two-lane gameplay roads, T junctions and crossroads filter 12 cm paint across
the deck width. The renderer samples one prefiltered colour strip, including
the break in the centre line at each mouth. A T keeps the edge opposite the
side road. A crossroads leaves the centre clear and marks all four approaches.
This affects only how the generated
deck looks. The collision surface, grading, save recipe and material choices
on authored road meshes are unchanged.

Editor-built T junctions, crossroads and roundabouts also filter the original
paint on the approach arms, including the curved inner line around the island.
This uses the stock two-lane asphalt and marking finishes. It works on existing
generated junction meshes without a rebake. Changing those finishes, hiding a
part or overriding a texture keeps the authored mesh and its own materials.
Thin custom markings can still alias at distance.

To exercise a level T graded onto one painted terrain tile, build matching
`judas_editor`, `judas_export` and `judas_terrain_author` tools with Vulkan
enabled. Use a fresh output directory.

```sh
python3 tools/workspace_storage.py run -- python3 -B tests/test_runtime_tee_grade.py build/native build/tee-grade
```

The fixture checks opt-in grading, cut and fill, preserved paint, and
rejection of busy, out-of-bounds and out-of-height-range edits. It drives
the Workshop car on the contact deck and checks all three mouths before
saving and after a cold native export load.

### Gameplay crossroads

Choose [the six-point X recipe](judasjs/terrain.md#runtime-crossroads)
for a four-arm junction. Use one elevation for a level deck. For a slope,
the centre, heading and right end define the plane. Place the other three
ends within 1 mm of it. The steepest direction can rise up to 8 cm per
horizontal metre. Leave bank at zero. The game can move the junction and
rejoin all four arms in a single edit. Supplying terrain IDs explicitly
opts into grading one or two matching tiles. Omit the IDs to leave terrain
alone.

The Workshop driving check uses the same car as the T tests. It crosses
the joined mouths, checks clearance over the tile seam, rejects invalid
replacements and restores the edited road in a fresh process. Use a new
output directory for each route. The example below uses a 3.54% slope.
Omit `--sloped` for a level deck.

```sh
for route in through left right; do
    python3 tools/workspace_storage.py run -- python3 -B tests/test_runtime_tee_slope.py build/native ".cache/cross-slope-$route" --crossroads --sloped --drive "$route"
done
```
