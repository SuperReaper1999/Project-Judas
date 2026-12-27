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

## Automated checks

```sh
python3 -B tools/workspace_storage.py run -- build/native/judas_water_review_tests
python3 -B tools/workspace_storage.py run -- python3 -B tests/water_review/desktop.py build/native build/water-review-desktop
```

The native test checks actual terrain support, immersion, volume, support load
and lift, plus the render surface field and a wet/dry witness. The desktop
check needs a Linux display, both graphics backends and JudasJS build tools.
It opens the editor, plays and stops, moves a native export, hides the
project directory and compares a fresh player with another process loading
the save. It leaves logs, captures and the test outputs in the chosen folder.
Review the captures separately. These checks do not certify human usability.
