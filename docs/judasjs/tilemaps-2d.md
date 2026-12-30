# Paint and change tile cells

Validate atlas coordinates on a small map. Check the sprite and solid layers separately. Walk across a changed cell after publication to confirm collision matches the intended tile.

Tilemaps compile to ordinary engine objects and support authored and runtime
cell edits. See [sprites](sprites-2d.md), [sprite sheets](sprite-animation.md)
and [planar physics](physics-2d.md) for the underlying public components.

## Make and paint a level

1. Create a 2D project and import a PNG through the Asset Browser. Use the sprite
   sheet editor to slice it into frames and save a `.judassprite` palette.
2. Right-click that sheet in the Asset Browser and choose **Paint tilemap from
   this sheet**, or open **Window → World → Tilemap painter**. Choose the
   **Sprite-sheet palette** and click **Create tilemap**. The new root is selected immediately.
3. Select a tile thumbnail and enable **Paint in Scene view**. Left-drag paints;
   right-drag erases. Rectangle tools fill or erase an inclusive cell rectangle.
   Fast brush strokes interpolate cells. Release commits one undoable action;
   Escape cancels the draft. Middle-mouse panning and wheel zoom remain available.
4. Turn painting off to select scene objects normally. Select a grid root or one
   of its generated children to return to its painter. Save the scene normally.
5. Use the layer controls to add decoration above or below collision tiles.
   Collision, sorting layer and order are per layer; flips are per painted cell.
   Open **Layer and grid settings** to resize cells or rebuild from the palette.

The palette uses stable frame keys. Renaming/reordering frames does not retarget
painted cells. Removing a used frame rejects rebuilding. After changing a palette,
use **Rebuild from palette** deliberately; saved runtime sprites do not depend on
the editor being open. Changing the source image dimensions requires re-slicing.

## Collision and ownership

A grid compiles to ordinary sprites and static MK2 planar boxes, merged into
rectangles within 16×16-cell chunks. Erased holes remain holes in real collision.
Use native planar bodies/controllers for gameplay; decorative sprites have no
implied physical thickness. Solid layers may not overlap at the same grid cell.

Move/rotate the grid root as a fixed frame. For physical grids, leave root and
ancestor scale at one and change **Cell size** instead. The root/ancestors must
not be moving physical bodies, motors, ragdolls, deformables, wheels or sockets.
A rotated level needs actors and gravity in that same physical plane.

Generated children belong to the painter. Editing/removing them independently
makes subsequent rebuilds reject rather than overwrite your work. Undo those edits
or use **Detach grid; retain ordinary objects** before customizing them. Detaching
is deliberate: the objects remain, but that grid stops being paintable.

Hierarchy duplication copies an independently editable grid and remaps its
managed identities. Deletion removes its recipe in the same Undo action. Prefabs
retain the compiled sprite/collider subtree; edit the source scene to paint the
original grid. Prefab instances do not carry an editable palette recipe.

## Runtime, persistence and limits

No `Tilemap` JavaScript API is added. Existing entity, sprite, physics, trigger,
scene and save APIs operate on compiled objects. Runtime entity changes do not
rewrite the editor's source recipe. Streaming and modern saves restore ordinary
native body state; standalone exports include the referenced image/palette.

Current bounds are **2,048 occupied cells per grid, eight layers**, coordinates
−512…512, and cell dimensions 0.01…100 metres. Each cell is a normal sprite entity;
this is a practical bounded level editor, not an infinite-world tile renderer.
Frame pivots are centered and art fills the cell. Animated tiles, slopes,
one-way collision tiles and moving grids are not provided by the tile painter.
These limits do not change existing 3D or small sprite projects.

Try [Tilemap Workshop](../../projects/tilemap_workshop/Tilemap_Workshop.judasproj).
WASD/arrows move, Space jumps on the trail, 1/2 switch trail/village, R restarts,
F6/F7 save/load. Collect stars through real triggers and push the physical crates.

## Runtime cell editing

On the authored grid root entity, call this in authoritative `fixedUpdate`:

```js
grid.setTile('ground', 10, 0, 'stone', {flipX: true});
grid.setTile('ground', 10, 0, null); // erase
```

The first argument is the authored layer ID. X and Y are integer cell
coordinates from −512 to 512. Use a frame ID from the grid's registered
sprite sheet. Optional flip flags default to false. Each call updates only the
edited sprite. A solid-layer edit recompiles only that layer's affected 16×16
collision chunk; unchanged colliders retain their actual physics handles. A
decorative-layer edit does not rebuild collision. The runtime and editor share
the same sprite and merged-collider compiler.

Each call completes synchronously before returning. It no longer copies the
world, flattens its hierarchy, rebuilds the entire map or roundtrips the scene
through serialization. The bounded recipe is still parsed/validated/encoded,
palette/image admission is checked, and live references are scanned without
copying definitions. Calls are therefore not constant-cost or free; avoid
rewriting every tile every frame. See the [measured qualification](tilemaps-2d.md).

Normal world saves retain the updated recipe and generated entities.
Unchanged generated children keep their IDs. Replacement children get
new IDs, so gameplay should identify a tile by grid, layer and cell.
The authored scene on disk stays intact. An invalid edit leaves the
previous recipe and collision in place.
Touched managed children must still match their recorded fingerprints. User
children and joint anchors prevent unsafe replacement. Unrelated customized
children are left alone; a full editor rebuild still validates the entire map.

This path supports scene-owned grids with an unparented, unrotated,
unit-scale root and cell positions that round-trip in the world's local
coordinate frame. Streamed region and prefab-instance grids are outside
this editing path. Authored tilemaps in those workflows retain their
existing rendering and collision. Active online sessions reject edits
because tile changes are not replicated. If you use closure-only
exports, include the grid's sprite sheet as an explicit runtime asset.

## Incremental publication and lifetime

Runtime editing compiles only the edited sprite and, for a solid layer, its
16×16 collision chunk. Editor baking and runtime patches use the same compiler;
there is no second collision mesher. Unchanged keys/fingerprints retain IDs and
actual collider handles. Changed definitions are validated and staged before
anything is retired or the durable recipe is published. Invalid requests, manual
target changes, user children and live joint anchors reject without replacing
existing geometry. Decorative edits never rebuild colliders.

Generated replacements now own and release their atlas demand. The independent
reference-count control failed before the ownership correction; one replacement
and forty repeated replacements now retain the same reference count. Authored
atlas demand transfers to removable ownership when its tile is first retired.
Rollback releases staged demand too.
