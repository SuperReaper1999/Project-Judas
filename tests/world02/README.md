# Revisit a geographic edit

Generate one site at a time. Save an edit near a seam, travel to a second site and return. Compare the original owner and terrain revision before changing the next feature.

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
expand **Coordinates** and choose **View ground** at 0°, 45°. The
three nearby features are a curved graded road about 70 m long and two
ponds. Select a name under **Visit a place** to return to it. The last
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

## Atlas

One scene on a 16,384 m radius planet. The authoring pass uses the actual
editor to place ten geographic features. The fixture supplies the starting
world, input map, scripted traveller, overlay and decorative children on the
three solid foundations. The player script uses the geographic IDs from
this specific scene for its water pulse and diagnostic probes.

Atlas intentionally uses two parallel height waves to give its settlements
flat sites and its coast a natural slope. From orbit you should see narrow
bands of sea in the troughs. The two waves have amplitudes of 9 and −4.5 m.
The sea sits 9 m below the reference sphere. The viewport check uses Pillow
and NumPy to compare the visible land and sea against this equation,
including the far hemisphere after a rapid turn.

In a fresh output path on the same desktop build, create the project once.

```sh
python3 -B tools/workspace_storage.py run -- \
  python3 -B tests/world02/atlas.py build/native build/atlas-review --part author
```

Open `build/atlas-review/Review/Atlas.judasproj` in the editor. Choose
**View planet** in Scene and right-drag the globe. Double-click a spot to
visit, or use **Places** to return to a named feature. For coordinates,
select **World** and expand **Coordinates**. Or select a road,
a foundation or a pond in the hierarchy and press **F** over Scene to frame
it from the local surface. The sites below
are latitude and longitude in degrees. Click **Play** for the trip.

| Key | Location | What to try |
|---|---|---|
| 1 | Harbour, 0, 45 | Walk across the curved road. Pass the turquoise market shelter and swim into the centre pond. F pushes water in this Advanced pond. The second pond uses Basic water. |
| 2 | Highlands, 45, 0 | Follow the road past the orange shelter, across the junction and onto the opposite approach. |
| 3 | Southern Coast, −30, 180 | Walk down the slope past the striped beacon. Wade out and hold Space to swim up. Return to Harbour. |

**WASD** moves, mouse looks, **Q** dives and **V** switches to an overhead
view. Use **F6** on the Highlands road, visit the coast, then **F7** to
return to the exact saved world. During fast travel, allow the arrival
card to clear before walking. It checks the previous render's coverage
after the camera changes. It is bounded to 150 simulation ticks and does
not pause the simulation. The traveller is recreated at each chosen
destination. It keeps the saved identity on load. The shelters and beacon
are visual landmarks on solid pads, without wall or roof collision.

For the automated journey, use the same build, project and output directory.
Keep source unchanged between the build and native export. With a desktop
session, the GTX 970 and Pillow installed, the full check is

```sh
python3 -B tools/workspace_storage.py run -- bash -ec '
  for part in focus editor export player timing
  do
    python3 -B tests/world02/atlas.py build/native build/atlas-review --part "$part"
  done
  for cell in 1 2 3
  do
    python3 -B tests/world02/atlas.py build/native build/atlas-review-$cell --cell "$cell" --part author
    for part in focus editor player timing
    do
      python3 -B tests/world02/atlas.py build/native build/atlas-review --cell "$cell" --part "$part"
    done
  done
'
```

Cells 0–3 run OpenGL 720p, OpenGL 1080p, Vulkan 720p and Vulkan 1080p in
order. Authoring varies by a fraction of a pixel across resolutions. The
four gameplay checks deliberately reuse the first project and one relocated
native export, including the same ten source revisions. Keep the editor
closed on that project during the player tests. Each test temporarily hides
the editable folder to catch dependencies on authoring files.

On the saved Atlas, the [viewport gate](viewport.py) starts without a
selection and sends mouse and key input through Scene. It checks the
silhouette on both hemispheres, ground picking, F, the two view buttons
and a clickable return to Harbour. It also verifies that browsing left
the source tree unchanged. Run the four cells sequentially with

```sh
python3 -B tools/workspace_storage.py run -- \
  python3 -B tests/world02/viewport.py build/native \
  build/atlas-review/Review/Atlas.judasproj build/atlas-views
```

Repeat the same viewport command with a fresh output directory and
`--create` to check the Scene toolbar. A temporary writable Atlas starts
with no selection. The pointer lands, cancels a stroke, raises and paints
a hill, draws a pond, grades a road and places a solid base. It crosses
to the opposite hemisphere, checks a trip to orbit and back preserves all
12 pond points, rejects a pond in the ocean, discards the
draft and builds on higher ground. The test revisits the first site by
its label, checks history and reopens the saved scene in a fresh process.
The input Atlas stays unchanged.

The **focus** pass opens the saved scene on a fresh profile, checks the
first view and frames three features with **F**. It opens the Coast lookout
foundation, visits Highlands and checks the values upon returning. It
changes the width, undoes, redoes and undoes again. It checks transform
handles for the base, a child and a mixed selection. The project files
must match the pre-test inventory.

The uninterrupted route checks road and foundation rays, support, water
occupancy, pulse delivery, dormant quantity, stored displacement and air.
Three separate cold starts compare later fixed-tick samples to this route.
The first cell also obstructs a backup destination in a private profile
and checks that a further process can reopen the prior save. The timing
run renders every frame without screenshots or save waits. Its
`journey.json` reports travel separately from exploration, including
hitches. `timing.json` describes the last 500 presentations. Device memory
samples include the desktop and can miss brief peaks.

The smaller fixtures remain useful for individual workflows. Pass the same
arguments to `ridge.py` for a driven junction and `tunnel.py` for a walk
through an excavated seam. `basin.py` tests two physical ponds alongside
a Basic pond. `ocean.py` tests full-planet Basic sea occupancy.
