# World Workshop

## Harbour

The fixture starts from the Planetary Workshop's Explorer, font and radial
gravity. It uses the Water Review HUD. The authoring test starts with an
empty 16,384 m radius globe. It activates the real Inspector controls and
sends screen-space pointer events at locations projected into Scene. It
supplies the selection and coordinates directly. It tests the tools, not
whether someone can discover them without coaching.

Build the editor, player, exporter and `judas_planet_geography_tests` via
the [workspace guard](../../docs/WORKSPACE_STORAGE.md). Use a fresh output
directory in a desktop session. For example, on Linux with OpenGL at 720p:

```sh
python3 -B tools/workspace_storage.py run -- bash -ec '
  build/native/judas_planet_geography_tests
  for part in author editor export player timing
  do
    python3 -B tests/world02/harbour.py build/native build/harbour-review --part "$part"
  done
'
```

Open `build/harbour-review/Review/Harbour.judasproj`. Select **World**,
expand **Go to a place** and choose **View ground** at 0°, 45°. The
three nearby features are a curved graded road about 70 m long and two
ponds. Select a name under **Go to a place** to return to it. The last
pond is on a different face at −30°, 180°. For the editing workflow see
[local roads and independent ponds](../../docs/PLANETARY_TERRAIN.md#local-roads-and-independent-ponds).

Press **Play** and walk straight ahead with **W**. The route follows the
cube boundary across the road, through the first pond and up its far
bank. **V** toggles the overhead camera. **Space** swims up, **Q** dives,
**O** requests an origin shift and **F6/F7** save and load.

For the other desktop settings, use `--cell 1` (GL 1080p), `2` (Vulkan
720p) or `3` (Vulkan 1080p). Use a fresh output for each independent
authoring run. Reuse the first editable project and its one relocated
export for all four editor, player and timing checks. Run sequentially.
The player test hides the generated source project until the process
finishes. It checks terrain support, the road collider, unsupported
immersion, four saved geographic revisions and fourteen matching samples
through 390 fixed steps after the first comparison on a fresh process.
The player check needs Pillow. It also rejects even a single clear-sky
pixel below the known horizon across five fixed views. It caught cracks
at both tile-local float origins and coarse/fine LOD transitions. The
timed pass uses a separate fixed 60 Hz input route with every frame
presented, requested swap interval zero, 157 warmup and 500 measured
intervals. No screenshots, save requests or service waits in that pass.
Timing results describe this small fixture alone.

The editor test deliberately drags the first pond over the second. The
conflict must leave the original scene and the editable draft intact.
After draft Undo it moves and shrinks the first pond and checks scene
Undo, Redo, saving, canonical seam ownership and partial preview reuse.
The native gate also covers all edges and corners, immutable source
identity, deletion, repeated rebasing, stale input and damaged saves.

## Three-face corner

Use the same sequence with `tests/world02/corner.py` and a fresh output
directory. Select **World** and view ground at 35.26439°, 45°. The ridge
runs across the meeting of three faces. One cancelled drag leaves the
document clean. The next strokes raise, lower, smooth, flatten and paint.
A single Undo removes the whole paint stroke. Redo and Save retain the
same height revisions. The native gate also checks all eight corners,
the brush over protected ground and 97 passes over a fixed area.

Play walks over the coloured ridge. Both this check and Harbour use
`.walk` in addition to `.drive` in the editor. The former holds W,
the latter alone only waits for physics. In the relocated game this
check saves on the crest, starts a fresh process and checks the descent
against the uninterrupted run. See [planetary terrain](../../docs/PLANETARY_TERRAIN.md)
for brush, memory and attached-chart limits.
