# Adaptive mesh displacement

Use the existing [mesh relief material](MESH_RELIEF.md). Only GPU displacement
asks for generated geometry. The desktop GL and Vulkan paths use one policy.

Before batching, estimate the projected height in pixels from the material
scale, largest object scale, viewport height and vertical projection. Perspective
uses view depth to the near side of the bounding sphere. Up to 1, 2 and 4
pixels request levels 2, 4 and 8 respectively. Beyond that request 16.
Every triangle in an instance has the same level, including shared edges.
The batch key separates levels. Shadow passes use the camera decision, including
off-camera casters, and the shadow cache accounts for view-dependent detail.

For even level L the base surface costs 1.5 L² triangles per source
triangle. Halve L until the base fits 2,064,384 bytes (three 56-byte
vertices per triangle). The 512-triangle input limit allows at least L=4
before cache pressure. A mesh with more than 65,536 source vertices also
falls back to bound the input readback. The first eligible use reads the
immutable mesh once to count edge incidence by exact endpoint positions.

On each triangle with any unpaired edge, raise the inner factor to L+2,
remap the inner ring onto the original perimeter and extend the exposed
outer segments down to 3% of the height scale below the base. Shared
segments keep the surface height. The extra ring costs 6L triangles
per boundary triangle, including degenerate segments. The full stream
including the rim is charged before allocation. This closes the exposed
profile against a backing surface. It does not supply a roof underside,
weld different assets, smooth mismatched UVs or normals, or morph between
levels. Collision and visibility bounds remain unchanged.

The hard renderer-wide limit on live generated vertex storage is 24 MiB.
Streams over 1 MiB can only be added while the resulting total stays
within 11 MiB. This reserves space for coarse detail. Under pressure reclaim
entries unused this frame and last frame, at most one sweep per frame. Try
coarser levels, then a compatible resident finer stream, then the base mesh.
Memory pressure can change which level is available on a return trip.
The limit excludes source buffers, textures, driver allocation overhead and
allocations pending retirement on the GPU.

## Reproduction

Build judas_material_tests and judas_submission_queue_tests. Unpack ambientCG
Bricks059 and MetalPlates006 1K JPG maps together, preserving file names.
Run with a desktop display and a fresh output path.

```sh
"$build/judas_submission_queue_tests"
python3 -B tests/check_relief_street.py "$build" "$maps" "$out"
```

The test creates 12 individually sized brick fronts and pitched metal roofs
using colour, normal and displacement maps. It renders a directional shadow
and a ground receiver. It checks matching triangle counts, image differences,
sky gaps, cache bytes and the denser source variant. The pressure case extends
the row to 48 sections and permits fallback. Inspect the PNGs around level changes.

## Historical fixed versus adaptive comparison before perimeter closure

GTX 970, NVIDIA 580.196.07, OpenGL 4.6 and Vulkan 1.4.312. The fixed engine
was 7b9c5266 with the street fixture added. Both versions used the original
open eaves, 32 source triangles per panel and the same route. Reproduce that
cut with JUDAS_STREET_ORIGINAL_EAVES=1 in a direct fixture run. The default
visual test adds a fascia and underside because the original sheets exposed
sky from below on both renderers.

Each process started with an empty geometry cache. One initial frame includes
shader setup and synchronous capture, followed by a 91-frame sweep and the
same 91 frames warmed. Times are medians of three alternating process runs
per variant, in ms. Frames include shadow, colour and glFinish, without swap
or a frame cap. Driver shader caches were retained. These are renderer tests,
not whole-game or release performance qualification.

| API | Size | Variant | First | Warm p50 | p95 | p99 | Max | Peak bytes |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| opengl | 720 | fixed | 17.172 | 1.505 | 1.783 | 1.977 | 2.161 | 49545216 |
| opengl | 720 | adaptive | 13.482 | 0.736 | 1.063 | 1.131 | 1.220 | 12257280 |
| vulkan | 720 | fixed | 25.973 | 1.636 | 1.905 | 2.063 | 2.096 | 49545216 |
| vulkan | 720 | adaptive | 24.952 | 0.735 | 1.002 | 1.096 | 1.177 | 12257280 |
| opengl | 1080 | fixed | 17.960 | 2.043 | 2.398 | 2.610 | 2.701 | 49545216 |
| opengl | 1080 | adaptive | 15.753 | 1.176 | 1.746 | 1.906 | 2.105 | 18579456 |
| vulkan | 1080 | fixed | 25.565 | 2.171 | 2.514 | 2.659 | 2.667 | 49545216 |
| vulkan | 1080 | adaptive | 24.366 | 1.190 | 1.654 | 1.905 | 2.004 | 18579456 |

The fixed peak is the sum of the 24 captured streams (12,288 triangles ×
three vertices × 56 bytes each). Adaptive peaks are live buffer counters
logged by JUDAS_RELIEF_STATS=1. The original route dropped from 589,828
triangles including shadow to 111,748 near at 720p or 168,196 near at
1080p and 9,220 far at either size. No flat fallback was used in this row.

The first development runs after changing shaders saw 47 ms GL and 102 ms
Vulkan at 720p. These outliers are outside the repeated runs above. One
preliminary fixed 720p GL capture was abnormally dark. A direct repeat and
the three matched runs rendered normally. The cause remains unconfirmed.
The comparison does not establish a cold-driver hitch bound.

On the closed-eaves sweep, both backends agreed on per-frame triangle counts.
Review of the close-ups, level transitions and ground shadows found no obvious
open seams or large pops. This is sampled still inspection, not a guarantee
against temporal shimmer. The original roof gap was visible at fixed level
16 too. Moving the roof lower alone made it intersect the brickwork.

* With 24 meshes of 512 source triangles each, levels 2 and 4 emitted 3,072
  and 12,288 triangles per mesh. Peak was 23,740,416 bytes and neither backend
  fell back. A repeat approach can receive coarser detail after the cache fills.
* With 96 such meshes, even level 2 for all panels would exceed the budget.
  Both backends peaked at 24,772,608 bytes and recorded 13,860 base-geometry
  draws each across all passes, sweeps and capture frames. Near and far totals
  stayed equal in that saturated case. The pressure test checks the bound and
  fallback explicitly. It does not claim further distance savings there.

## Backed sheet regression

The original Moor End control used a 32-triangle open sheet 1 mm above the
roof, with corrugated iron height at 0.050 local scale. Looking along the
roof exposed sky between the raised surface and its backing. Increasing
the span to one continuous 192-triangle surface reproduced the gap. On
both desktop backends the perimeter ring closed the gaps at the three
sampled distances. The close crop had 411 interior sky pixels on the
short sheet and 188 on the continuous sheet before closure, zero on both
afterwards. This checks the exposed profile above the backing, excluding
the ladder and the space underneath the building at distance.

The synthetic two-triangle panel now captures 960 triangles at level 16.
The colour and depth tests assert continuity through its centre. The
separate light projection tests cast depth. The real roof has a broad
existing shadow, so the extra silhouette has little effect there. Brick
parallax remains most apparent at a grazing angle and does not move the
shadow boundary. A height map cannot replace authored overhang geometry.

The 24-panel dense sweep peaked at 22,720,320 bytes on both APIs without
fallback. The 96-panel pressure case peaked at 24,643,584 bytes, falling
back as expected. The direct renderer test bypasses player preparation.
Its initial dense frame still cost 22.01 ms on GL and 48.43 ms on Vulkan.
These cases remain expensive if introduced all at once during play.

### Moor End player timings

GTX 970, NVIDIA 580.196.07, modern desktop GL and Vulkan, offscreen SDL,
shadows on, no swap wait or frame cap. One fresh process per run with
driver caches retained. The same scripted camera reveals the hidden sheet
at frame 32. Warm active-frame times cover 33–180 excluding screenshot
frames 50, 75, 120 and 180. No discarded simulation time. Timings in ms.
The comparison uses the original d3260268 executable and the patched player.

| API | Height | Reveal before → after | Warm p50 / p95 / p99 / max after | Shader at load | Four captures at load |
| --- | ---: | --- | --- | ---: | ---: |
| GL | 720 | 17.19 → 6.07 | 5.48 / 6.05 / 6.23 / 6.62 | 0.27 | 1.84 |
| GL | 1080 | 10.57 → 5.90 | 5.47 / 5.93 / 6.29 / 6.33 | 0.27 | 1.80 |
| Vulkan | 720 | 21.82 → 5.81 | 4.98 / 6.06 / 6.82 / 8.55 | 0.60 | 5.74 |
| Vulkan | 1080 | 17.76 → 6.69 | 6.10 / 6.66 / 7.11 / 7.15 | 0.60 | 5.88 |

Peak generated bytes increased from 2,580,480 to 3,286,080. Capture timing
includes the GPU query wait and any first pipeline creation, excluding
the source topology readback. An intermediate Vulkan run that prepared
only level 16 spent 8.55 ms generating level 8 at frame 165. All four final
runs generated the four levels before frame zero. The measured win is
first visibility. Vulkan 1080p warm median increased from 5.73 to 6.10 ms
in these individual runs. No sustained speedup or cold-driver guarantee.
