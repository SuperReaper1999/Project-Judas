# Import, cook and reload an asset

Import one texture and assign it to a visible mesh. Keep the asset and its tracking metadata together. Save and reopen before exporting. If an edit appears in the source preview but not the player, compare the tracked ID and the cooked dependency used by the export.

Start with the default residency policy. Enable budgets only after checking which resources must remain available while a region loads.

## Authoring and cooking

Preserve source art. In the editor Asset Browser, select a texture or rigid
model, expand **Cook / LOD / residency**, choose settings and cook. CPU preparation
runs on the existing import worker queue; publication is accepted only in Edit
mode for the same project. A new asset receives an ordinary asset ID. Recooking
keeps that ID and invalidates its resource generation. Assign the cooked asset
through the existing mesh/texture fields; cooking does not silently rewrite scenes.

The standalone authoring tool is also available:

```sh
cmake --build build --target judas_cook -j2
build/judas_cook artwork/column.obj Assets/column.judasmesh
build/judas_cook artwork/paint.png Assets/paint.judastex 2048
```

Arguments after destination are maximum texture dimension, LOD level count,
maximum estimated object-space LOD error, texture semantic (0 sRGB color,
1 linear data, 2 tangent-space normal), texture mode (0 automatic BC1/BC3,
1 RGBA). Settings are validated, not silently repaired. Byte determinism is tested for
the same cooker build/settings/input; cross-architecture byte identity is not promised. The C++ cook settings
also expose reduction ratio and projected error tolerance. Animated meshes are
explicitly rejected by the rigid LOD cooker. For skinned glTF or GLB assets,
use [authored skinned LODs](MODEL_IMPORT.md#authored-skinned-lods) in the normal import recipe.

`.judascook` recipes record relative source/dependency paths, SHA-256 hashes,
settings and the output hash. Publication rechecks source dependencies. Stale
prepared work cannot overwrite a newer source. The editor can check freshness
explicitly; export refuses a stale cook when its authoring recipe is present.
Copy the source, output and recipe together when relocating an authoring project.
Keep recipes under version control alongside cooked assets.

Recipes/source art are not runtime dependencies. An exported game can load a
valid cooked asset without its authoring recipe. This is intentional, not an
assertion that an absent source is up to date. Export a project from its authoring
copy; do not discard recipes to bypass freshness checks.

## Textures: `.judastex`

Source RGBA8 images produce a complete mip chain down to 1×1. Opaque color/data
uses BC1; alpha uses BC3. Normals retain RGBA channels. Lossless RGBA is selectable.
Color mips filter in linear light with premultiplied alpha, data mips linearly,
and normal mips renormalize vectors. Set the semantic correctly; filenames do not
infer it. Non-power-of-two dimensions and partial compression blocks are supported.
Mips are optionally losslessly deflated on disk, then uploaded in their GPU format.

Hardware without the applicable block format expands the chain to RGBA8. This
preserves function but costs more GPU memory and decode time. PBR color maps use
sRGB views while data maps remain linear. Source imported materials remain
self-contained; rigid mesh cooking also cooks their embedded images by map role.
External material asset IDs remain normal dependencies.

This is whole-texture residency, not virtual texturing or per-mip streaming.
BC compression is lossy and unsuitable for every image: inspect UI, text,
transparent edges, masks and normal maps; use RGBA where needed. No BC5, ASTC or
ETC2 cooker is included. Mobile-specific compression optimization is deferred.

### Choosing a smaller cooked color chain

Set `JUDAS_COOKED_COLOUR_MAX_EDGE=512` before starting the desktop player or
editor to limit the longest edge of cooked base color and emissive maps referenced
by PBR and unlit `.judasmat` files. The host accepts decimal values from 0 to
4096. Zero or unset keeps full resolution. Invalid input logs a warning and
keeps full resolution. The SDK equivalent is
`host.Resources().SetCookedColourMaxEdge(512)` on the owner thread.

Each new material request snapshots the limit. Cache hits and pending loads
keep their original resolution. Change the limit before loading a project or
let unreferenced materials evict and reload. At a safe point after releasing
all users, SDK callers can release the material and request it again. Reacquire
the handle after publication. Standalone texture requests, instance texture
overrides, raw PNG/JPEG files, legacy materials, embedded mesh images and
linear maps including height keep their normal behavior.

The worker reads, validates and decodes the whole file, then retains the finest
level that fits and every smaller level. For example, 127×65 capped at 32
starts at 31×16. The renderer uploads this suffix from level zero through 1×1
using the existing sRGB path. BC fallback expands only the retained levels.
The ledger charges texture payload in the chosen upload format per material
binding, so shared images can be counted more than once. Vulkan may defer
image creation until first use. The cap does not bound file IO, peak decode
memory, driver allocation size or total scene memory. Inspect alpha masks and
fine patterns before choosing a limit.

Overlapping asynchronous material loads using the same texture directory can
reuse decoded source images. Each binding reads its input and compares the
encoded bytes before reuse. A batch retains at most eight successful source
decodes within the smaller of 8 MiB and 1/32 of the resource budget. This
temporary storage counts toward prepared CPU bytes. Concurrent first reads
may decode independently. Cooked mip chains bypass this cache.

Run `JUDAS_COOKED_COLOUR_MAX_EDGE=32 build/judas_asset_pipeline_tests <fresh-root> --colour-720`
for the SDK render and release checks. Use `--colour-1080` for 1920×1080 and
set `JUDAS_GRAPHICS=vulkan` for a Vulkan-enabled build.

## Geometry: `.judasmesh`

The cooker preserves base triangle positions, order and physical source identity.
It welds only identical complete attributes **and** source identities. Physics and
import consumers see the base index stream; extra LOD indices are render-only.
Rigid models retain material/primitive boundaries, source provenance and maps.

Reduced levels use meshoptimizer attribute-aware simplification, preserving
borders and material parts. Their stored absolute errors are estimates from the
simplifier, not certified Hausdorff bounds. Visual inspection is still required.
One shared vertex buffer and additional index ranges trade some resident index
memory for reduced drawing work. Vertex fetch is not independently decimated.

Each actual view selects a level from projected error, viewport height, projection,
nearest bounding-sphere distance and maximum transform scale. Perspective,
orthographic, split and secondary views make their own selection. Large-world
positions use existing local presentation frames. Source geometry and physics
are unchanged by camera distance. Runtime vertex deformation disables precomputed
LOD selection because its original error estimates are no longer valid.

`render.lod-multiplier` is authorable, serialized and prefab-overridable. Default
1 uses the cooked tolerance; 0 forces full geometry; larger values permit coarser
geometry (range 0–32). This is rendering policy, not collision quality. No new
JudasJS runtime binding is introduced by asset-cooking.

## Optional memory budget

Set project `visualBudgetMiB` (0–65536), or its editor project setting. **0 is the
default and keeps legacy eager, pinned ownership.** Reopen the project after
changing it. A positive value enables demand residency for cooked mesh/texture
visual references. Source assets, explicit references and nonvisual dependencies
retain normal ownership. This does not make simulation assets evictable.

Main, split and enabled secondary camera interests contribute demand, including
cached cameras between updates. Visibility honors render layers and publication.
Two frames of grace absorb adjacent-frame changes. Unreferenced, no-longer-demanded
resources become LRU eviction candidates. Shared asset IDs share one resident
resource. Returning views reload it through the ordinary asynchronous pipeline.

The budget is soft: an active or pinned working set can exceed it. Statistics
report that overcommit instead of discarding required resources. GPU generations
make stale mesh/texture/material handles fail safely when slots are reused.
The byte ledger includes actual buffers, compressed/uncompressed mips, material
images and color views; prepared CPU bytes and pinned bytes are reported separately.
Driver allocation overhead, built-ins, text atlases, framebuffer pools and the complete application RSS
are different measurements. A single upload is not preemptible, so an individual
large upload can exceed the normal resource-pump time slice.

GPU handles never enter saves. Asset IDs and author settings do; restored worlds
reconstruct their owners and visual demand. The visual budget is excluded from
save content identity because changing a render memory policy must not invalidate
an otherwise compatible save. Scene streaming still owns entity publication;
visual residency does not resurrect unloaded simulation objects.

## Formats, failures and limits

Versioned little-endian envelopes validate checksums, sizes, indices, mip chains,
provenance and bounded metadata before publishing resources. They are trusted
project formats, not a security sandbox. Publication retains the previous output
on ordinary errors; interrupted process/filesystem failure can leave recovery
files. It is not a crash-atomic transactional filesystem or a content-addressed
remote asset service.

Meshoptimizer v0.25 and stb_dxt provenance/licenses are in `third_party` and runtime
notices. Standard sources are still supported; neither cooking nor the residency
option is mandatory for small projects.
