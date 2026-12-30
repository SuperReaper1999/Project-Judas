# Spend relief detail where it changes the silhouette

First establish a closed, correctly shaded fixed-detail surface. Compare it with adaptive detail from the same grazing view. Inspect outside borders as well as internal tile edges. Thin sheets need backing where the recessed material exposes an edge.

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
