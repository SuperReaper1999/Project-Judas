# Two-lane roads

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

Use 2–256 points and a 4–16 m width. Keep the root unparented with identity
rotation and scale. Avoid overlapping bends and coplanar ground colliders.
There is no junction generation or terrain grading. The player loads baked
assets and does no spline sampling.

Run the desktop integration check with a built editor and exporter using
`python3 -Bu tools/workspace_storage.py run -- python3 -B tests/test_road_editor.py build/carnage23/native /tmp/new-road-run`.
Supply a fresh scratch path. The test automates document edits and drives
a copy of Vehicle V2 Workshop with steering and throttle inputs.
