# Mesh height maps

In the material asset Inspector choose **PBR**, opaque alpha and **Height R linear**.
Use a texture whose red channel goes from black (low) to white (high).
Choose **Height mode**, raise **Height scale** from zero and save. Use UV0
with valid tangents and the shared material tiling, offset and Flip V.
The height map has its own sampler but no independent UV transform.
Use a separate material asset for a different height setup.

* **Off** is the default. Existing five-map materials and model archives still load.
* **Parallax occlusion** uses 10–32 depth layers with a refined crossing.
  Scale is a UV distance. Start around 0.02. The ray offsets UV0 shading maps
  only. UV1, geometry, depth and cast shadows stay unchanged.
* **GPU displacement** uses scale in local mesh units, from zero to one.
  White lifts the surface by the full scale along the interpolated normal.
  Start with a small value relative to the panel size. Pair with a matching
  normal map for fine lighting. Shading normals are interpolated, not rebuilt.

## Import and cook

A glTF material can opt in with this custom material-level member. The texture
index refers to the glTF textures array. Use either parallax or displacement.

```json
{"extras":{"judasHeight":{"texture":2,"mode":"displacement","scale":0.18}}}
```

The importer resolves the texture like the other glTF maps. Native material files
use map 5 and an optional relief record (mode 0/1/2 and scale). The model archive
and cooked mesh retain height data. Older readers may reject the sixth slot.
Reimport previously cooked source after adding the extras.

## Support and limits

Both effects target modern desktop OpenGL 4.5+ opaque PBR mesh rendering.
Vulkan, portable GL, Android and Web use ordinary shading. Unsupported draws,
missing height and zero scale leave the base surface in place. No automatic
switch from displacement to parallax. Terrain uses its own material system.

Displacement requires one static, immutable, unskinned triangle primitive,
at most 128 input triangles and no additional LODs. On first use GL_PATCHES
feeds level-16 tessellation control and evaluation shaders. The GPU samples mip
zero and captures the resulting triangles in a vertex buffer. Colour, depth
and shadow draws reuse it, including instanced draws. A separately assigned
shadow proxy remains a different mesh. First use includes shader compilation
and a synchronous primitive count query. Each mesh caches up to four variants
by height texture, sampler, scale, UV transform and range. Each input triangle
costs about 63 KiB of captured vertices per variant. Avoid animating UV transforms.

Collision and visibility bounds remain those of the original mesh. Leave margin
for displacement near frustum edges. Split normals, mismatched UV seams or
different heights on neighbouring patches can open cracks. This is intended
for small continuous panels.

## Reproduce on Linux with a display

Use a fresh output directory and a build containing judas, judas_editor,
judas_material_tests, judas_model_import_cli and judas_material_workflow_fixture.

```sh
export JUDAS_GRAPHICS=opengl SDL_AUDIODRIVER=dummy
"$build/judas_material_tests" "$out/ordinary"
export JUDAS_RELIEF_TEST=1
"$build/judas_material_tests" "$out/panel"
python3 tests/check_mesh_relief.py "$out/panel"
python3 tests/test_material_workflow.py "$build" "$out/import"
```

The panel uses the same grazing camera and two source triangles throughout.
The mask check compares colour coverage against shadow depth with the same
projection, allowing rasterisation differences. Timings cover 120 warmed
frames with glFinish after each frame, excluding swap, first-use generation
and the separate shadow capture. They measure this renderer fixture only.

GTX 970, NVIDIA 580.196.07, OpenGL 4.6, 67° grazing panel. Times in ms.

| View | Mode | Triangles | p50 | p95 | p99 | max |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 720p | Off | 2 | .271 | .399 | .654 | .656 |
| 720p | Parallax | 2 | .399 | .546 | .781 | .781 |
| 720p | Displaced | 768 | .347 | .492 | .729 | .729 |
| 1080p | Off | 2 | .520 | .668 | .900 | .900 |
| 1080p | Parallax | 2 | .641 | .774 | .993 | .995 |
| 1080p | Displaced | 768 | .531 | .628 | .886 | .896 |

Parallax changed 102,458 and 341,929 pixels respectively above a 15/255
channel threshold without changing either outline. Displaced colour and
shadow masks differed over 0.328% and 0.327% of visible area.
