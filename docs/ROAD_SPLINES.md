# Road and rail splines

In a saved project scene open **Create → Road spline**. Click in Scene to
extend the bend at New point Y. Drag a point horizontally or edit its XYZ
values. Select the earlier point of a segment to insert a midpoint.
Use Remove point to delete it. The outline previews the bend. Choose asphalt
and paint materials or use the supplied defaults.

**Create road** builds a static mesh and continuous triangle collider.
Save the scene before closing. Escape closes the tool. Select the road root
and use **Edit selected road → Apply changes** to revise it. Undo and redo
switch revisions. Only applied edits survive a scene save. Keep the complete
Assets/Roads folders including metadata and .roadsource files with the project.
Earlier revisions can still be referenced by other scenes.

Use 2–256 points and a 2–32 m base width. Keep the root unparented with identity
rotation and scale. Avoid overlapping bends and coplanar ground colliders.
There is no junction generation or terrain grading. The player loads baked
assets and does no spline sampling.

Run the desktop integration check with a built editor and exporter using
`python3 -Bu tools/workspace_storage.py run -- python3 -B tests/test_road_editor.py build/carnage23/native /tmp/new-road-run`.
Supply a fresh scratch path. The test automates document edits and drives
a copy of Vehicle V2 Workshop with steering and throttle inputs.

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
