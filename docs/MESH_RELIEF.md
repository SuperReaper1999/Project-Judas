# Build a recessed material
<!-- judas-feature: 2.4.0-alpha.1 | Opt-in | Author parallax and geometric displacement -->

Compare a flat surface and a relief surface from the intended viewing distance. Use a profile view to check the silhouette and the depth of cut edges. Bake the source channels before packaging. Material depth alone cannot change walking collision.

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
