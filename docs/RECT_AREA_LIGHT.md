# RENDER-01 · one rectangular PBR emitter

## Scene Settings

Open **Scene Settings → Rectangular light (PBR)** in Edit mode and choose
**Add rectangular light**. The default is a 1 m square at (0, 3, 0) facing
down. Place a PBR receiver on its emitting side. Set the panel centre,
direction, width axis, full dimensions and linear RGB radiance. Moving
the width axis rotates the footprint about the direction. Set radiance
to zero to keep the panel with no output. **Remove rectangular light**
deletes the setting. Edits participate in undo and redo.

A scene owns at most one panel. It is independent of the sun and point/spot
objects. These six settings are an optional group in a JudasScene 3 settings
block. The example faces a wall at z = 0.

```text
  rect-centre 0 1.6 1.5
  rect-direction 0 0 -1
  rect-width-axis 1 0 0
  rect-width 3
  rect-height 0.6
  rect-radiance 2 0.75 0.25
```

Omit the whole group for ordinary scenes. Existing files without it keep
their serialized form and fingerprint. Partial or duplicate groups, invalid
values and unknown fields such as rect-shadows fail loading. A scene using
the group requires the updated reader. Its optional fingerprint record covers
the full panel. Runtime origin changes translate the centre and reject shifts
that would exceed local bounds. The editor viewport, authored camera pass
and runtime publish or clear the slot from scene settings. The panel has no
parent transform and does not expose a gameplay scripting API.

## Standalone C++ authoring

Use the initialized renderer after setting the view and before submitting meshes.
Finish drawing and flushing that view before changing the light. State persists
until replaced, cleared or the graphics program is recreated. Re-publish for
each camera, including a null pointer for a view with no rectangle.

```cpp
RectAreaLight panel;
panel.centre = {0, 3, 0};
panel.direction = {0, -1, 0};
panel.widthAxis = {1, 0, 0};
panel.size = {3.0f, 0.8f};
panel.radiance = {1.0f, 0.9f, 0.8f};
bool accepted = renderer.SetRectAreaLight(&panel);
// Submit and flush the PBR receivers here.
renderer.SetRectAreaLight(nullptr);
```

The renderer copies values immediately. Invalid input returns false and
clears the slot. Explicit clearing succeeds. All quantities are finite in
the current local world chart. Centre and axis components have magnitude
at most 1e6. Direction faces the illuminated side, unlike the sun vector
which points toward the source. Both axes need length at least 1e-5.
The renderer projects widthAxis onto the emitter plane and rejects a sine
of the angle between axes below 0.001. Full width and height each span
[0.001, 1e5] world units. RGB radiance is scene-linear in [0, 1e6].
Larger panels emit more total power at equal radiance.

## Existing paths and scope

Light.h and lighting/LightingWorld.cpp provide Point and Spot snapshots.
RenderLightGrid packs four texels per local source, with position, range,
colour, spot cone and shadow data. SetLighting supplies directional light
and ambient separately. Neither input has a finite emitting surface.
This API supplies one additional direct term to the shared mesh PBR pass
without changing tiled records, shadow allocation or the scene format.

The shader evaluates the existing surface response at 25 cell centres.
Each contribution is weighted by the cell's solid angle. Nearby cells use
the signed four-corner integral of h / distance³, where h is the receiver's
perpendicular distance from the emitting plane. Beyond four cell diagonals
the midpoint projected area approximation avoids subtractive cancellation.
The surface response already includes the receiver cosine. There is no
artificial range cutoff. The rear side and points within 1e-5 world units
of the plane receive zero. Near contact, extreme aspect ratios and glossy
materials can reveal sampling structure or miss narrow highlights.

Only direct illumination of PBR surfaces is supported. There is no visible
source geometry, occlusion, shadow, indirect bounce, probe update, volumetric
contribution or gameplay exposure integration. Legacy and unlit materials
bypass this term. Only desktop OpenGL and Linux Vulkan via the standard
bridge are targeted here. There is no hardware performance claim.

## Reproduce

In a configured native build with JUDAS_VULKAN=ON, an X display and both
drivers available, run the following from the repository root. Use fresh
output directories. The registered rendering test defaults to 720p.

```sh
python3 tools/workspace_storage.py run -- cmake --build build -j4 --target \
  judas_rect_area_light_tests judas_shader_library_tests judas_lighting_tests judas_lighting_lists_tests
for t in judas_shader_library_tests judas_lighting_tests judas_lighting_lists_tests; do
  python3 tools/workspace_storage.py run -- build/$t || exit 1
done
for api in opengl vulkan; do
  for height in 720 1080; do
    JUDAS_GRAPHICS=$api python3 tools/workspace_storage.py run -- \
      build/judas_rect_area_light_tests "$height" "build/rect-$api-$height" || exit 1
  done
done
```

For editor and export evidence, install the project’s pinned parser and
provide Pillow, a desktop display at least 1920×1080 and a writable data
directory. Use a fresh output directory. The test copies Browser Player Lab
into a fixture, applies the panel through the editor document automation,
checks undo/redo, rejects an invalid edit, saves and loads a fresh document.
It restarts normal Play with and without the panel, then exports, moves the
source away and starts the relocated player from outside its package.

```sh
python3 tools/workspace_storage.py run -- cmake --build build -j4 --target judas_editor judas
python3 tools/workspace_storage.py run -- python3 -Bu tests/desktop_rect_area_light.py build build/rect-desktop
```
