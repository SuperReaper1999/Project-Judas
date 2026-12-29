# Navigation

Current navigation API (introduced in navigation). Navigation proposes traversable routes and steering;
[CharacterMotor](character.md) resolves authoritative collision-aware movement.
Destination choice, chase, link traversal, animation and combat belong to project JS.
Navigation does not read input, gravity or player state, and never writes entity transforms.

## Obtaining navigation

```js
import {navigation} from 'judas';
const point = navigation.sample({x: 2, y: 0, z: 4});
const route = navigation.path({x: 0, y: 0, z: 0}, {x: 8, y: 0, z: 4});
```

An enabled authored `NavigationSurface` loads a registered `.judasnav` asset through
the ordinary asynchronous ResourceManager. Initial queries can return null/failed
while resources load. `navigation.errors` reports missing, stale or invalid bakes.
No Recast bake runs in standalone. Each RuntimeWorld owns its own mutable Detour
mesh/cache; asset layer bytes are immutable and shareable.

## Coordinates, profiles and areas

All query points/results and guidance vectors use Judas **local world-space metres**,
not huge absolute coordinates. M23 provides a fixed double-precision absolute origin;
no live rebasing exists. Each surface object's position/rotation supplies a navigation
frame, converting world geometry to local +Y traversal up and back. This internal
axis does not imply world up or gravity: CharacterMotor independently samples Judas gravity.

Project profiles have stable numeric IDs and names, radius/height/slope/climb.
A query selects one profile, default ID 0. Incompatible profile IDs do not route
through another profile's bake. Project navigation areas (IDs 0..61) are separate
from tags, collision layers and render layers. Deleted IDs are retired; default ID 0
is retained. Up to 64 lifetime profile IDs. Changing settings requires rebaking.

`NavigationFilter` accepts `profile` (name or ID), `includeAreas` and `excludeAreas`
(name arrays), and `costs` (object keyed by area name, finite values >= 1).
An absent include list permits all areas; an empty list permits none. Exclusions win.
Unknown profile/area filter names or invalid values throw TypeError. Unknown cost
object keys are ignored; use names from `navigation.areas`. Costs apply to Detour
polygon routing and explicit link distance; changing cost does not alter physics.

## `navigation.sample(point, range = 2, filter = {})`

Returns `{position, surfaceId, surface, area}` or null. Range is a positive Euclidean
search limit (<=100 m in JS); Detour first searches a local bounding box, then Judas
checks actual distance. Ties are deterministic by surface iteration order. `surface`
is a normal safe entity wrapper, `area` a stable project area ID.

## `navigation.path(start, end, filter = {})`

Returns `{status, corners, distance, areas, revision}`. Status is `complete`, `partial`
or `failed`. Endpoints are snapped within a 2 m search box on compatible surfaces;
first/last corners are resolved positions, which can differ from requested points.
A partial path ends at the reachable boundary; it must not be treated as arrival.
`distance` sums corner segments and link gaps, in metres. `areas` lists traversed
area IDs. `revision` identifies the world cache revision, not a persistent handle.

Each corner has `{position, linkId, link, linkEnd}`. Ordinary corners have linkId
`"0"`, link null and a zero linkEnd. A special corner identifies an explicit
link and its world-space exit. Disconnected surfaces/regions can connect through
these authored endpoints; Detour supplies each on-surface segment. Cross-region
endpoint search is bounded by authored content and uses deterministic order.

## `navigation.raycast(start, end, filter = {})`

A navigation traversal test, **not** a [physics raycast](physics.md). Returns a
NavigationLocation at the traversable endpoint/boundary, or null if no valid start.
Compare the returned position with the requested endpoint to identify blockage.
Detour tests in the surface's local horizontal plane: it does not answer aerial,
vertical clearance or visual line-of-sight questions. Returned height is interpolated
from the query endpoints; sample the result if you need surface height. Use physics
casts for clearance/visibility.

## Registry/status snapshots

- `navigation.areas`: `[{id,name}]`.
- `navigation.profiles`: `[{id,name,radius,height}]`; metres, immutable snapshots.
- `navigation.errors`: `[{entityId,message}]`; diagnostic snapshots, not callbacks.

## `entity.navigation` / `NavigationAgent`

Returns a wrapper if the entity owns an agent, otherwise null. A disabled agent
still has a wrapper so `agent.enabled = true` can re-enable it; state/control calls
on disabled agents throw ReferenceError. All calls reacquire the entity definition;
stale/destroyed entity handles throw ReferenceError. No native pointer is exposed.

- `setDestination(point)`: finite world point; marks route for recomputation, returns bool.
- `clear()`: forget route/destination, zero guidance; returns true.
- `stopped`: read/write bool; suppress guidance without forgetting destination.
- `enabled`: setter-only bool; changes component state, reads yield undefined.
- `configure({profile,includeAreas,excludeAreas,costs,speed,arrival,cornerDistance,repathSeconds,avoidance})`:
  Partial settings patch. Speed is in m/s and cadence is in seconds.
  `cornerDistance` is the positive distance in metres for advancing to a route
  corner or entering a link. `arrival` separately controls destination tolerance.
- `state`: snapshot with destination, hasDestination, stopped, path, steering,
  remainingDistance, reached, nextCorner, onLink, linkId/link, linkEnd.
- `steering` / `remainingDistance`: conveniences returning snapshot values.
- `completeLink()`: acknowledge script traversal, advance route corner; false unless onLink.

`state.path` contains native linkId fields in its corners; use `world.entity(linkId)`
if needed. Top-level `navigation.path` additionally constructs link wrappers.

Navigation updates before scripts' `fixedUpdate`, reading actual prior motor/body
poses. Motor foot sampling includes the rotated shape offset; other movers use
their observed root point, projected onto nearby navigation space for progress.
Destination and configuration changes request the next update. Complete routes
normally follow the configured repath cadence. A failed or partial route can
retry early when the world navigation revision changes, including after a
temporary obstacle moves or disappears. This retry waits for pending tile
updates to settle and at least 0.25 simulation seconds since the last search.
Revisions during that wait coalesce. Unrelated navigation changes can also
trigger this retry. Shorter configured intervals and explicit refreshes still
apply. Submit a destination once, since repeatedly setting it forces a search.
Stopped agents keep their destination and accrue time without searching.
The next active update checks the same conditions. An agent on a link still
waits for traversal acknowledgement. An idle agent does no path search. Destination arrival uses resolved route
and tolerance; no movement is enforced. Local avoidance uses Detour's adaptive
velocity sampler with observed nearby agents. It is advisory, not guaranteed crowd
separation, motor-to-motor collision or a second positional simulation.

At a special link, guidance stops and `onLink` becomes true. JS decides whether
and how to cross. Call `completeLink()` only after performing traversal. There is
no automatic jump, ladder behaviour or teleport.

### Walk a live terrain seam

Give each adjacent planar landscape its own live surface. Place an explicit
bidirectional link with one endpoint on each walkable interior. In the
[test walk](../../tests/test_terrain_navigation_pair.py), the two ends are
1.5 m either side of the seam. The motor and agent share the same character.
Use agent steering on a complete route. During the link, supply horizontal
motor velocity toward the exit, limiting the last step to the remaining
distance. Preserve vertical velocity. Check actual proximity and support on
the destination tile before acknowledging the link once. A failed path or
lost support is a reason to stop or replan in your game.

A [paired terrain edit](terrain.md) updates both live navigation surfaces.
It does not move the authored endpoints. Recheck them after edits that could
bury the path or create an unsafe slope. Run
`python3 tests/test_terrain_navigation_pair.py build/native build/new-walk`
with a fresh output path to exercise a disabled link, the crossing, a shared
raise and the return walk after a full-world load.

## Obstacle and link control

- `entity.navigationObstacle`: null or `{enabled,cylinder,halfExtents,radius,height}`.
- `entity.navigationLink`: null or `{enabled,bidirectional,start,end,area}`; endpoints world-space.
- `entity.setNavigationEnabled("agent" | "obstacle" | "link", enabled)`: bool;
  false for an absent component. Ordinary entity transform changes move an obstacle.

TileCache rebuilds affected tiles incrementally. Installation/removal can take several
fixed updates; path revision changes after updates finish, then agents repath. Boxes
use conservative surface-frame AABBs; cylinders align to the navigation frame's up.
Use these for doors/crates/modest slow blockers, not every fast-moving rigid body.
Changing a navigation obstacle never adds/removes its separate physical collider.
Links follow authored/explicit transform writes; physics-driven moving link endpoints
are not synchronized automatically in navigation. Surface enabling is authored; runtime
setters cover agents, obstacles and links, not moving/enabling surfaces.

## Lifetime and limitations

Scene replacement, reload and Stop discard routes, agents, links and mutable caches.
Snapshots are detached values; entity wrappers remain subject to normal safe-handle
rules. Session JSON can store game intent, not a live navmesh/path pointer.
[save-slot slots](saves.md) preserve destination/settings, stop and link-progress state;
restoration rebuilds corridors against ordinary baked resources, not saved Detour pointers.

Recast is locally 2.5D; arbitrary **orientation** is supported, whole-planet continuous
curvature/streaming is not. Use separate locally oriented surfaces and explicit links.
Current budgets: 4096 bake grid tiles, 16384 serialized layers, 256 obstacles per
surface, 512 polygon/corner query buffers, 32 avoidance neighbours. Buffer-limited
paths are partial. collision-authoring bake extraction uses authoritative cooked mesh/hull faces
and independently oriented box/sphere/hull compound children. Boxes use exact
collider faces; spheres/terrain use finite tessellations of real collision surfaces.
Changed physical geometry invalidates the bake fingerprint; render meshes are not
substitutes for collision sources. Modifier boxes
are conservatively projected. No moving navmesh surface, live rebasing or runtime bake.

See [authoring/baking](../NAVIGATION.md), [worked navigation script](examples/navigation.js),
[input](input.md), [motor](character.md), [physics](physics.md), and [animation](animation-ragdolls.md).

### Edit existing obstacles and links in Play

`entity.setNavigationObstacle({halfExtents: {x: 1, y: 2, z: 4}})`
patches an existing obstacle's carving volume. Supported members are
`enabled`, `cylinder`, `halfExtents`, `radius`, `height`, and
`updateDistance`. Lengths are metres. Physical collision is separate.
The edit leaves the baked source asset alone. Tile-cache carving
publishes on navigation updates and may take several updates to settle.
Runtime edits cap obstacle half extents, radius and height at 100 m.
Detour handles at most eight touched tile layers per obstacle on each surface.
An oversized edit against a loaded surface throws and preserves the previous
settings and carve. If a later surface load or obstacle move exceeds the limit,
navigation reports the error and keeps any previous carve on that surface.
Bake permanent blockers into the mesh or split large dynamic blockers into
smaller obstacles.

`entity.setNavigationLink({localEnd: {x: 0, y: 0, z: 4}, bidirectional: true})`
patches an existing link. Supported members are `enabled`, `bidirectional`,
`localStart`, `localEnd`, `radius`, and `area` (a registered numeric ID).
Endpoints are in the owner's local orientation and metres. The readback
still provides world-local `start` and `end`, alongside the local values.
Routes see the new link at the next navigation update. Agents already
traversing a link retain the current handoff until the script completes
or clears it. Other active routes replan after an explicit edit publishes, without waiting
for their normal repath interval.

Both setters preserve omitted fields, return false if the component is absent,
and reject invalid patches atomically. Call from authoritative gameplay.
Neither setter creates components or changes the authored scene on disk.

## Native Terrain V2 surfaces (Experimental)

A native landscape can own a Navigation Surface with an empty `nav.surface.asset`.
Use the landscape Inspector's **Live terrain navigation** option and configure
coverage/profile in its Navigation Surface card. This is explicit source-owned
navigation, not a missing bake: it reads actual terrain/cave collision, prepares
in the worker and publishes with geometry. Ordinary `navigation.sample/path`
and `entity.navigation` agents use it through the same APIs above. Scripts still
own movement and must apply steering through CharacterMotor or another mover.

Painting reuses navigation. Geometric edits invalidate routes; agents replan
against the published revision. Disabled terrain removes its navigation, while
reenabling restores the matching local data. Empty terrain may have an empty
walkable coverage. Region publication/removal, rigid placement, world-origin
changes and cold terrain restoration preserve the common ownership boundary.

Only the source's own geometry is included. Add navigation obstacles for other
props and use links or separate surfaces to connect authored regions. Local +Y
is traversal up. Whole configured coverage is currently rebuilt after a geometry
edit; incremental Recast tile preparation remains an optimization opportunity.
The native preparation budget is 16M raster columns including tile borders,
subject to the existing 4,096 tiles and Recast height-span limits. Invalid or
oversized configurations reject explicitly rather than dropping coverage.

Offline bakes also collect native terrain correctly. A separate static bake that
includes a landscape cannot silently follow its runtime edits; use source-owned
navigation or exclude that terrain's physical layer before changing geometry.
