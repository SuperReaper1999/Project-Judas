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

For even level L the captured vertex count is source triangles × 3 × 1.5 L².
At 56 bytes per vertex, one stream is limited to 2,064,384 bytes. Halve the
level until it fits. The 512-triangle source ceiling guarantees room for level 4
within that allocation and bounds the cost of the minimum level. Larger meshes
retain ordinary shading. Adjacent independent meshes need compatible edge
heights and a closed join. This system does not weld separate assets or morph
between levels. Collision and culling bounds remain unchanged.

The hard renderer-wide limit on live generated vertex storage is 24 MiB.
Streams over 516,096 bytes can only be added while the resulting total stays
within 14 MiB. This reserves space for coarse detail. Under pressure reclaim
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

## Fixed versus adaptive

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
