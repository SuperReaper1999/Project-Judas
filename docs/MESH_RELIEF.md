# Mesh height maps
<!-- judas-feature: 2.4.0-alpha.1 | Opt-in | Author parallax and geometric displacement -->

In the material asset Inspector choose **PBR**, opaque alpha and **Height R linear**.
Use a texture whose red channel goes from black (low) to white (high).
Choose **Height mode**, raise **Height scale** from zero and save. Use UV0
with valid tangents and the shared material tiling, offset and Flip V.
The height map has its own sampler but no independent UV transform.
Use a separate material asset for a different height setup.

* **Off** is the default. Existing five-map materials and model archives still load.
* **Parallax occlusion** uses 4–32 depth layers with a refined crossing.
  The ray length in filtered texels controls the layer count. A short ray
  through a distant surface needs fewer steps than a close grazing ray.
  At the intersection the height slope supplies missing normal detail.
  Normal strength 1 or higher leaves the authored normal in control.
  Without authored AO, parallax and displacement sample four directions
  at two distances to estimate how much ambient light reaches a recess.
  The sampling radius tracks the filtered pixel footprint. This local
  shading cannot cast a shadow on another surface. Use mipmapped heights.
  Scale is a UV distance. Start around 0.02. The ray offsets UV0 shading maps
  only. UV1, geometry, depth and cast shadows stay unchanged.
* **GPU displacement** uses scale in local mesh units, from zero to one.
  White lifts the surface by the full scale along the interpolated normal.
  Start with a small value relative to the panel size. Pair with a matching
  normal map for fine lighting. During geometry capture Judas takes
  central differences of height and transforms the slopes into the local
  surface plane. The sampling radius depends on scale and texel size,
  keeping the slope consistent across tessellation levels. The bottom
  of each rim shades outward. Degenerate faces retain the source normal.
  If a strong normal map already contains the broad shapes, lower its
  strength to avoid exaggerating slopes.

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

Both effects target opaque PBR mesh rendering on modern desktop OpenGL 4.5+
and the default desktop Vulkan renderer. Both consume the same material.
Vulkan displacement requires the tessellationShader feature and
VK_EXT_transform_feedback with stream queries, a 56-byte capture stride
and room for the maximum patch buffer (8,257,536 bytes). The device can
still run parallax without tessellation. Set JUDAS_VULKAN_TESSELLATION=0
to test the ordinary displacement fallback. The experimental
JUDAS_VULKAN_NATIVE_MESH=1 bisect path bypasses the shared mesh submission
and is outside this support. Portable GL, Android and Web use ordinary shading. Unsupported draws,
missing height and zero scale leave the base surface in place. No automatic
switch from displacement to parallax. Terrain uses its own material system.

Displacement requires one static, immutable, unskinned triangle primitive,
at most 512 input triangles and no additional LODs. On first use GL_PATCHES or a Vulkan patch list
feeds adaptive tessellation control and evaluation shaders. The GPU samples mip
zero and captures the resulting triangles in a vertex buffer. Colour, depth
and shadow draws reuse it, including instanced draws. A separately assigned
shadow proxy remains a different mesh. The first eligible material creation compiles the shared shader. The player
prepares resident static props at startup, including initially invisible
props, in non-streaming worlds. It tries the finest allowed level then
coarser ones and stops starting speculative captures at 8 MiB resident.
Previously drawn meshes keep their existing levels. Unprepared variants,
streamed meshes, runtime changes and cache misses still pay for capture
and a synchronous primitive count query. Vulkan flushes the capture and
waits for it. Avoid spawning many unique patches in a frame. The cache key includes height texture, sampler, scale, UV transform, range and detail.
Avoid animating UV transforms. See [adaptive relief](ADAPTIVE_RELIEF.md) for the
24 MiB cache limit, detail policy and measurements.

Collision and visibility bounds remain those of the original mesh. Leave margin
for displacement near frustum edges. Split normals, mismatched UV seams or
different heights on neighbouring patches can open cracks. This is intended
for small continuous panels.

## Keeping recessed detail visible at walking distance

For relief materials without an environment map, the desktop shader weights
ambient light by the change in upward-facing area between the surface and its
shaded normal. This approximates a brighter sky and darker ground in Y-up
scenes. It does not change direct light, scene exposure, or the environment
map path. An irradiance map is preferable for interiors.

For shallow masonry or corrugated panels, bake visibility before filtering
the height map. This keeps narrow joints visible as mip levels change.
Run the offline tool with Python, NumPy and Pillow. Supply one tile's physical
width and length and the full black-to-white height in the same units.

```sh
python3 tools/bake_relief.py brick-height.png brick-ao.png --size 2.4 2.4 --depth 0.037
```

The input is a linear grayscale or RGB image (red channel). The output is
a new grayscale PNG. Repeat wrapping is the default. Use `--clamp` for a
nonrepeating surface. Import as linear **Occlusion** on UV0 with the same
tiling and orientation as the height map, then save the material. Keep the
original height texture. Rebuild the bake if its source or proportions change.
The example corresponds to a parallax scale of about 0.0154 on a square,
untiled UV island. A mortar groove spanning a quarter of the height range
will be about 9 mm deep.

Full-strength authored occlusion supplies broad visibility in place of the
second ring of parallax samples or the displaced surface's visibility estimate.
With full-strength normal and occlusion maps, parallax uses the supplied
normal and skips neighbourhood reads after the interpolated ray hit. If the
supplied AO lacks fine detail, lower its strength to retain both sampling radii. The bake costs an extra
texture and sampler read when no AO was previously present.

### Corrugated sheets

Count the ridges across the entire panel, including repeats. Spend the
source grid across the ridges instead of along their length. For example,
28 ridges per tile at 2.64 repeats span about 74 periods. An 8 by 12 grid
at tessellation level four only gives 48 intervals in V and aliases badly.
For a straight planar sheet with the same UVs, a 1 by 148 grid gives 592
intervals at level four. Its 296 source triangles are still within the
512 triangle limit. The grid itself is flat. The GPU supplies the height.
Use more rows along a ridge if the sheet bends or carries large dents,
and recheck silhouette and cache usage when changing the grid.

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

## Historical desktop parity run before slope lighting

Use the ambientCG Bricks059 1K JPG archive unpacked locally. Set BRICK_PREFIX
to the filename prefix including the trailing underscore before Color.jpg,
NormalGL.jpg and Displacement.jpg. Raw captures are compressed per case.
Run in a fresh output directory with the storage guard passing.

```sh
set -e
export SDL_AUDIODRIVER=dummy JUDAS_RELIEF_TEST=1
for scene in synthetic brick; do
  unset JUDAS_RELIEF_BRICK
  if [ "$scene" = brick ]; then export JUDAS_RELIEF_BRICK="${BRICK_PREFIX:?}"; fi
  for angle in grazing edge; do
    unset JUDAS_RELIEF_EDGE
    if [ "$angle" = edge ]; then export JUDAS_RELIEF_EDGE=1; fi
    for api in opengl vulkan; do
      dir="$out/$scene-$angle-$api"
      mkdir -p "$dir"
      JUDAS_GRAPHICS=$api "$build/judas_material_tests" "$dir" >"$dir/run.log" 2>&1
      gzip -1 "$dir"/*.ppm "$dir"/*.pgm "$dir"/*.depth "$dir"/*.cast
    done
  done
done
python3 tests/check_relief_parity.py "$out"
```

GTX 970, NVIDIA 580.196.07, OpenGL 4.6 and Vulkan 1.4.312. The 67° and
87° orthographic views use parallax/displacement scales of .045/.18 for
the synthetic panel and .008/.016 for brick. Before perimeter closure each backend captured 768
triangles from two inputs. Depth from the camera-aligned shadow pass and
the separate oblique light agreed between backends within 1e-5. The wall
receiver changed only for displacement. Maximum foreground mean absolute
colour difference across all pairs was 0.272 on a 0–255 scale. The real
brick texture loses fine detail near edge-on and level 16 cannot reproduce
every narrow mortar joint. The synthetic folds deliberately exaggerate relief.

Warmed frame times in ms per cell are p50 / p95 / p99 / max. These isolated
draws exclude presentation, gameplay, the receiver and driver validation.

| Surface | View | API | Size | Off | Parallax | Displaced |
| --- | --- | --- | --- | --- | --- | --- |
| brick | edge | opengl | 720 | 0.217 / 0.255 / 0.582 / 1.184 | 0.227 / 0.256 / 0.360 / 1.028 | 0.229 / 0.251 / 0.556 / 1.046 |
| brick | edge | opengl | 1080 | 0.313 / 0.337 / 0.633 / 0.968 | 0.335 / 0.366 / 0.657 / 1.246 | 0.332 / 0.356 / 0.647 / 1.155 |
| brick | edge | vulkan | 720 | 0.321 / 0.372 / 0.460 / 0.643 | 0.330 / 0.382 / 0.496 / 0.655 | 0.329 / 0.385 / 0.468 / 0.655 |
| brick | edge | vulkan | 1080 | 0.547 / 0.680 / 0.872 / 0.872 | 0.566 / 0.675 / 0.889 / 0.892 | 0.561 / 0.671 / 0.880 / 0.886 |
| brick | grazing | opengl | 720 | 0.289 / 0.320 / 0.611 / 1.056 | 0.350 / 0.473 / 0.670 / 1.265 | 0.317 / 0.337 / 0.639 / 1.130 |
| brick | grazing | opengl | 1080 | 0.479 / 0.587 / 0.800 / 1.279 | 0.610 / 0.735 / 0.929 / 1.409 | 0.519 / 0.625 / 0.834 / 1.321 |
| brick | grazing | vulkan | 720 | 0.374 / 0.429 / 0.507 / 0.696 | 0.441 / 0.539 / 0.753 / 0.759 | 0.395 / 0.435 / 0.532 / 0.721 |
| brick | grazing | vulkan | 1080 | 0.658 / 0.779 / 0.988 / 0.988 | 0.779 / 0.913 / 1.110 / 1.116 | 0.683 / 0.816 / 1.013 / 1.020 |
| synthetic | edge | opengl | 720 | 0.214 / 0.240 / 0.377 / 0.535 | 0.227 / 0.264 / 0.390 / 0.543 | 0.240 / 0.264 / 0.372 / 0.559 |
| synthetic | edge | opengl | 1080 | 0.307 / 0.324 / 0.426 / 0.440 | 0.331 / 0.349 / 0.475 / 0.646 | 0.356 / 0.483 / 0.675 / 0.678 |
| synthetic | edge | vulkan | 720 | 0.320 / 0.349 / 0.477 / 0.690 | 0.334 / 0.377 / 0.472 / 0.672 | 0.340 / 0.472 / 0.683 / 0.718 |
| synthetic | edge | vulkan | 1080 | 0.544 / 0.654 / 0.866 / 0.945 | 0.566 / 0.678 / 0.891 / 0.898 | 0.598 / 0.705 / 0.905 / 0.906 |
| synthetic | grazing | opengl | 720 | 0.312 / 0.340 / 0.481 / 0.700 | 0.396 / 0.424 / 0.780 / 0.786 | 0.324 / 0.350 / 0.476 / 0.675 |
| synthetic | grazing | opengl | 1080 | 0.480 / 0.598 / 0.831 / 0.832 | 0.589 / 0.713 / 0.912 / 0.983 | 0.492 / 0.621 / 0.817 / 0.984 |
| synthetic | grazing | vulkan | 720 | 0.364 / 0.408 / 0.503 / 0.694 | 0.433 / 0.544 / 0.757 / 0.761 | 0.384 / 0.421 / 0.524 / 0.707 |
| synthetic | grazing | vulkan | 1080 | 0.637 / 0.759 / 0.962 / 0.966 | 0.761 / 0.892 / 1.081 / 1.082 | 0.666 / 0.798 / 0.963 / 0.991 |

## Lighting regression

Use the panel and street runs above with the same authored materials.
The two-colour wave has no normal map or baked AO. In the middle of the
panel, UV shifts alone cannot produce a shade darker than the dark tile.
The panel check now requires both relief modes to produce darker troughs.
It fails on the previous player captures. Across the paired synthetic and
brick panels at both sizes and angles, the no-height renders, raw depth
from both views and cast receivers were byte-identical to fc604e17.

On the same [Moor End route](ADAPTIVE_RELIEF.md) the updated lighting
kept the exact four buffers (3,286,080 bytes). The shader uses extra
samples during displacement capture. Parallax uses an extra neighbourhood
sample at the hit and computes the mip once outside the march. A first
attempt with a gradient lookup per step and only angle-based stepping
raised the 1080p Vulkan brick median to 7.71 ms and was discarded.

Fresh Vulkan graphics caches on GTX 970 still showed an exceptional
frame 278 on the brick retreat, 701.39 ms before and 694.50 ms after.
Each trace recorded seven pipeline creations, 2.24 s and 2.19 s total
respectively. The candidate repeated that frame in 7.25 ms with the cache
populated. These totals do not identify the pipeline on that frame.
A separate intermediate GL run returned zero primitives on the first
capture and showed black surfaces. This had also happened during the
perimeter work. Preserve the log and check the full image if it recurs.

Matched 1080p repeats with populated caches on the same route, in ms.
Values are active-frame p50 / p95 / p99 / max. The two GL runs used
GPU diagnostics. The 720p revised medians were 5.48 and 5.81 ms for
GL roof and brick, 5.01 and 6.13 ms for Vulkan. Results vary between
runs and do not establish a sustained throughput improvement.

| API | Section | fc604e17 | Slope and cavity lighting |
| --- | --- | --- | --- |
| GL | Roof | 5.54 / 6.95 / 7.76 / 8.99 | 5.51 / 6.01 / 6.31 / 6.57 |
| GL | Brick | 6.14 / 7.51 / 7.80 / 7.82 | 6.16 / 7.96 / 8.16 / 8.23 |
| Vulkan | Roof | 5.73 / 7.81 / 8.03 / 8.21 | 6.18 / 7.11 / 7.32 / 7.59 |
| Vulkan | Brick | 7.78 / 10.05 / 16.98 / 29.14 | 7.45 / 9.56 / 17.14 / 30.39 |

### Cold blend pipeline and GL capture isolation

On the isolated Moor End player route (GTX 970, 580.196.07, offscreen,
uncapped, interval 0, shadows on), JUDAS_VULKAN_TRACE=1 identified a
691.13 ms creation for program 1 with only its blend state changed.
Single-colour passes now share that pipeline on devices with both dynamic
blend enable and equation. JUDAS_VULKAN_DYNAMIC_BLEND=0 forces the static
path for comparison. Depth-only, multiple targets and unsupported devices
keep static state. The 1080p cold run went from seven pipelines to six
(2209 to 1518 ms aggregate). Frame 278 went from 696.99 to 7.77 ms with
425 draws, 2,045,411 triangles and two steps in both. Frame zero still
cost 1724 ms including startup. Frames 250 and 297 still cost 29.91 and
18.72 ms. This is a hitch fix, with no sustained speedup established.

Active ms p50 / p95 / p99 / max, frames 33–180 and 182–309 excluding
screenshots. Vulkan uses fresh graphics caches, GL populated caches with
diagnostics. Peak generated storage 3,286,080 bytes, no dropped steps.

| Backend | Roof | Brick |
| --- | --- | --- |
| Vulkan 1080p trace before | 5.62 / 6.90 / 7.34 / 7.44 | 7.44 / 9.75 / 26.82 / 696.99 |
| Vulkan 1080p | 5.69 / 6.92 / 7.49 / 7.70 | 7.62 / 9.92 / 17.18 / 29.91 |
| Vulkan 720p | 5.13 / 5.86 / 6.40 / 8.77 | 6.25 / 8.92 / 17.06 / 28.46 |
| GL 1080p | 5.48 / 6.00 / 6.29 / 6.84 | 6.10 / 8.07 / 8.64 / 9.01 |
| GL 720p | 5.48 / 5.95 / 6.17 / 6.29 | 5.94 / 6.95 / 7.73 / 7.85 |

GL capture now uses a complete private draw target and private feedback
object. The relief fixture previously produced GL_INVALID_FRAMEBUFFER_OPERATION
and zero triangles with an incomplete caller framebuffer, losing discard,
feedback binding and texture selection. It now preserves those and generates
960 triangles at full detail. Both roof edge cases and both route resolutions
rendered cleanly. The historical black frame lacked a framebuffer trace,
so the link to this specific failure remains unconfirmed.

### First-use texture stalls on the same route

The remaining two stalls above were four late 2048² Vulkan images each.
Opaque instance colour CPU self time reached 24.29 and 13.29 ms.
The non-streaming player loading barrier now prepares resident static
material maps, including ordinary surfaces, before the relief checks.
It uses the existing Vulkan image and mip path. Speculative uploads are
limited to 1–32 MiB of source data per texture, with a 32 MiB staging
batch threshold and a conservative device heap check. This threshold
does not cap total ring memory. Streaming, dynamic objects, small maps,
oversized maps and memory pressure can still incur first-use work.
JUDAS_VULKAN_TRACE=1 logs image realization and successful preloads.

GTX 970, 580.196.07, offscreen, full shadows, interval zero, uncapped.
Active ms across frames 1–309 excluding seven screenshot readbacks
(302 samples). No clipped or discarded steps. Frame zero is separate.

| Player | p50 / p95 / p99 / max | Frame 250 / 297 | Frame zero |
| --- | --- | --- | --- |
| Vulkan 1080p warm before, trace | 6.64 / 8.74 / 12.29 / 29.46 | 29.46 / 18.96 | 226.54 |
| Vulkan 1080p warm | 6.58 / 7.88 / 8.57 / 8.66 | 6.60 / 6.79 | 176.04 |
| Vulkan 1080p cold, trace | 6.69 / 8.08 / 8.58 / 8.71 | 7.15 / 7.42 | 1635.46 |
| Vulkan 720p warm | 5.49 / 6.77 / 7.22 / 7.25 | 6.09 / 6.04 | 176.72 |
| GL 1080p warm | 5.70 / 7.07 / 7.71 / 7.88 | 6.21 / 6.96 | 177.47 |

Warm 1080p Vulkan matched 389 draws / 1,956,873 triangles and 450 /
2,150,312 at those frames respectively. All seven RGB captures matched.
Some other runs varied by a few draws. Cold trace preloaded 104 images
(605,107,520 source bytes). Cold peak RSS 1,578,992 KiB. Relief cache
peak remained 3,286,080 bytes. Preparation costs loading time before
frame zero. These numbers exclude that work and do not establish a
launch speedup or a sustained 120 FPS guarantee.
