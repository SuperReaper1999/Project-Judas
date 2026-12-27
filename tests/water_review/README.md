# Water Review

This directory supplies source assets for one **editable** editor project.
The native fixture cooks the landscape and applies the same Water Brush
recipes used by the Inspector. Open the resulting project, not this template.
From the repository root choose a new directory under the build guard.

```sh
python3 -B tools/workspace_storage.py run -- cmake --build build/native -j2 --target judas_water_review_tests judas_editor judas_export judas
python3 -B tools/workspace_storage.py run -- build/native/judas_water_review_tests --create build/WaterReview
JUDAS_ENGINE_ROOT="$PWD" build/native/judas_editor build/WaterReview/WaterReview.judasproj
```

## Tidal pool

Walk down the sand and swim out. Turn back towards the red float. Use
**L** for low tide, wait for the float to settle on the shelf, then **H**
for high tide. The distant gauge marks are 20 cm apart. Allow about
20–25 seconds of simulation for the rise to travel inland. The float can
remain partly wet while resting on the ground.

Use **WASD** and the mouse, **Space** to jump or swim up, **Q** to dive,
**V** for an overview, **R** to reset and **F6/F7** to save/load. The
tide controls request a level at the seaward edge of this finite volume.
They do not move the float, prescribe its path, or change the bed.

Stop Play. Select **Tidal inlet** and edit the water. Under **More water
settings** change **Wading shelf (m)**, Apply, undo and redo. The suggested
2.5 m shelf is inside a 7 m bank. A value of zero removes the shelf.
The sample tide buttons assume the original depth and Advanced mode.

## River bend

Press **2** from the beach. Look for water building up behind the orange
gate. **G** lifts the gate. Watch the bend fill, then the outlet on the
right. The finite flow settles. **F** returns up to 0.7 m³/s from the
outlet to the head through a metered pump with 1 m³ of holding space.
It starts off. **G** lowers the gate again. **V** changes the view.
**F6** saves the gate, pump and water, **F7** loads, **1** returns
to the beach and **R** restarts this river.

Open **Scenes/River.judas** for editing. Select the landscape and edit
its water. Change **Bed fall (m)** from 0.8 to zero to compare against a
level channel. Keep **Headwater release** on for both. The orange gate
and pump locations are authored for this bend. Reposition them if you
move the channel. The witness script expects Advanced mode.

## Windbreaks

Press **3**. Two equal pools face opposite windbreaks. **D** blows to
the right, **A** to the left. Give the water several seconds to respond
and follow the signed distance of each float from the centre mark.
The tall wall on the incoming side shelters its pool. The floats have
no wind component. **Space** calms the air over 1.5 s while the water
continues to move. **G** toggles gusts. Use **V** for a low view and
**R** to reset. **F6/F7** save and load. To change the response,
open **Scenes/Wind.judas** in Edit and select either pool. Its
**Fluid volume** has **Wind response** set to 1.

## Surf

Press **4**. Use **Space** for one wave, **F** for a continuous train.
The paddle takes 2.4 s to finish a cycle. Watch the orange float, the
spacing of crests and how far the leading edge runs past the orange mark
onto initially dry sand. **V** cycles overhead, beach and side views.
**R** resets the tank and **F6/F7** save and load it. The front rim is
cut down for the side view. The finite water domain has closed sides.

In **Scenes/Surf.judas**, select the coast. Under **More water settings**
change **Run-up room (m)** to vary the available dry strip. The script
assumes its original paddle and measuring stations. The native pulse
comparison uses the same drive and offshore depth over a flat bed and
the beach. It also checks a quiet coast and extended repeated forcing.

## Polar lake

Press **5**. Walk forward with **W**, swim across the centre of the lake
and hold **Space** to rise at the far bank. Try **Q** to dive. **F** sends
one impulse into the water near the red float. Watch its wake from above
with **V**. **R** resets the crossing. Use **F6** in the water and **F7**
after moving away. **1** returns to the beach.

Stop Play and open **Scenes/Planet.judas**. Select the planet or a patch
and choose **Draw water**. Try **Basic**, Apply and Undo. Advanced uses
one closed grid over four attached curved patches. Its cell size is 0.5 m.
The swimmer and float respond to radial gravity. The test compares the
same crossing with and without the impulse. It does not propel the float
directly. The impulse position assumes the original lake. See
[planet construction sites](../../docs/PLANETARY_TERRAIN.md#planet-construction-sites)
for limits.

## Automated checks

```sh
python3 -B tools/workspace_storage.py run -- build/native/judas_water_review_tests
python3 -B tools/workspace_storage.py run -- build/native/judas_water_review_tests --river
python3 -B tools/workspace_storage.py run -- build/native/judas_water_review_tests --wind
python3 -B tools/workspace_storage.py run -- build/native/judas_water_review_tests --surf
python3 -B tools/workspace_storage.py run -- build/native/judas_water_review_tests --planet
python3 -B tools/workspace_storage.py run -- python3 -B tests/water_review/desktop.py build/native build/water-review-desktop
```

The native test checks actual terrain support, immersion, volume, support load
and lift, plus the render surface field and a wet/dry witness. The desktop
check needs a Linux display, both graphics backends and JudasJS build tools.
It opens the editor, plays and stops, moves a native export, hides the
project directory and compares a fresh player with another process loading
the save. It leaves logs, captures and the test outputs in the chosen folder.
Review the captures separately. These checks do not certify human usability.
