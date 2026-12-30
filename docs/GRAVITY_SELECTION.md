# Choose gravity for a scene or actor
<!-- judas-feature: 2.6.0-alpha.1 | Included | Choose gravity and inspect entity overrides -->

For a conventional level, test a falling body with the scene default first. For a planet, compare the local down direction at opposite sites. Use mutual attraction only when other masses should affect the trajectory. Check region priority at overlaps and the fallback just outside.

## First gravity walkthrough

For ordinary ground, press **Ctrl+Shift+P**, search **Faithful** and create
**Gravity region**. This starts with a 40 × 40 × 40 m box. Centre it on
the playable area and check **Boundary** and **Half extents**. A box with
half extents (20, 20, 20) reaches 20 m either side on each local axis.
**Uniform** with world acceleration (0, −9.81, 0) uses Faithful gravity.
Rotating the object aims its local down axis. Adding the component to an
existing object instead starts with a radial sphere, so check **Pull**.

Open the shipped [Planetary Workshop](../projects/terrain_v2_planet_workshop/README.md)
in a writable project. In its Highlands scene, select **Radial gravity**. Its
**Gravity region** uses a sphere of radius 10,000 m and magnitude 9.81 m/s².
Press Play, walk with WASD and jump with Space on the supported surface.
Explorer changes its up direction as it moves around the planet. Stop before
editing the scene. The script owns the camera and jump behaviour.

| Goal | Authoring choice | What changes |
| --- | --- | --- |
| Flat floor or tilted room | Create → Gravity region → Uniform | Local −Y transformed by the region rotation, inside a box or sphere |
| Planet with consistent walking weight | Radial (Radical) | Pull toward the object's centre with constant magnitude away from the centre |
| Newtonian attraction | Celestial on participating physics bodies | Dynamic pairs attract according to mass and inverse squared distance. This does not create a walking region |

Try a small room in a scratch scene. Give a Uniform region box half extents
of (3, 2, 3) metres and magnitude 9.81. A +90° rotation around Z makes local
−Y point along world +X. Drop a dynamic box inside. Change magnitude to 0
for a zero-G room. The first matching region in scene order wins, including
a zero-strength region. Put the room before a broader background region.
Unclaimed space has zero spatial gravity. A zero acceleration does not remove
existing velocity. Boundaries include their edges. The field number in the
Inspector reflects authored order. Runtime precedence follows resolved scene
order after expansion. A smaller nested field has no automatic priority.

For a wall room, give the actor a supporting collider on the +X side and a
motor that follows local gravity. Test camera alignment and transitions
separately. Rotating gravity alone cannot provide adhesion or rotate a camera.
For a planet, centre the sphere on the planet and extend its radius beyond
the highest jump. Exactly at the centre the radial pull is zero.

For mutual attraction, start away from other fields. Place two dynamic
spheres apart and add **Celestial** to both. Each uses **Body** mass in kg.
Double the separation and the initial attraction drops to one quarter.
Ordinary prop masses produce tiny accelerations. The engine test uses
two 10¹⁴ kg bodies 30 m apart with opposite tangential velocities. This is
a physics fixture. The simulation samples each pair once at the start of
the fixed tick, applies equal and opposite impulses, then advances motion.
A pair involving a Coarse participant is handled separately, once. Smaller
fixed steps improve orbit accuracy. Close approaches, long integrations and
large world coordinates still need validation for your scene. A static body's
positive gravitational parameter (G × mass, m³/s²) supplies source data for
systems such as atmospheres. It does not add a dynamic pair or a region.

To change only one actor, select it and choose **Add component → Gravity
selection**. Under **Use gravity from**, choose **World acceleration** and
enter a vector in m/s², or use **Earth down** or **Zero gravity**. Switching
back from a field starts at zero. Choosing a named field by object ID samples
that source even outside its bounds. Remove **Gravity selection** via the
card's **…** menu to resume spatial routing. The field itself is unchanged.

For a script check in a normal 9.81 m/s² downward region, compare both queries
at the same point on an actor starting without a selection. This example
temporarily changes the actor, so use a test scene.

```js
// Import physics from 'judas' in the module. Run inside a behaviour method.
const p = this.entity.transform.position;
const g = this.entity.gravity;
const before = [physics.gravity(p).y, g.acceleration.y]; // [-9.81, -9.81]
g.setUniform({x:0, y:0, z:0});
const during = [physics.gravity(p).y, g.acceleration.y]; // [-9.81, 0]
g.clear();
const after = [physics.gravity(p).y, g.acceleration.y];   // [-9.81, -9.81]
```

A gravity change alone cannot attach feet to a wall or turn a camera.
Check [consumers and limits](#consumers-and-limits) before applying this to a rig.

## Default remains spatial

Absent `SceneObject.gravitySelection` means ordinary position-based gravity.
Existing scenes/projects require no migration and keep their canonical fingerprints.
FaithfulGravity/uniform and RadicalGravity remain ordinary GravityField implementations.
Gravity, support normal, attachment, reference frames and cameras remain separate.

The optional owner intent is either:

- **Uniform**: explicit finite world-space acceleration `{x,y,z}` in m/s². Zero is valid; magnitude is bounded at 10000.
- **Field**: stable existing authored gravity-source Entity identity. The source's actual field samples at the consumer position, independently of region bounds. RadicalGravity remains position-dependent.

`RuntimeWorld::SampleEntityGravity` is the shared resolution path. It looks up the
current source rather than keeping a durable native pointer. Sources' own selections
are not followed, so chains/cycles cannot replace field sampling. Missing/unpublished
source gives spatial fallback and `available:false`. Changing selection preserves
world velocity; there is no teleport, scripted force repair or automatic camera change.

## Public API

See [Entity.gravity reference](judasjs/physics.md#entitygravity--entitygravity),
[declarations](judas.d.ts) and [executed example](judasjs/examples/gravity-selection.js).

```js
this.entity.gravity.select(existingGravitySource);
this.entity.gravity.setUniform({x:-9.81,y:0,z:0});
const acceleration = this.entity.gravity.acceleration;
this.entity.gravity.clear(); // restore applicable zones at the current position
```

Selection chooses a field/acceleration. JS decides when and why. A wall-walking
project can raycast a real surface, choose acceleration opposite the hit normal,
and independently follow the motor's presented orientation with its camera.

## Consumers and limits

CharacterMotor samples the selected field for acceleration and its existing
bounded up reorientation. Support normals remain collision observations. Its
`gravityScale` still scales acceleration; it does not change selection. In zero
acceleration, the existing last usable orientation reference is retained.

Ordinary full/coarse local-gravity rigid bodies, gravity-enabled visual particles
and non-rigid deformables sample their owner intent. Kinematic bodies retain
prescribed motion. Selection is not implicitly inherited by children, bones or
an entire ragdoll; individually owned bone bodies may select explicitly.

Position-only `physics.gravity(position)` uses the spatial resolver; independent
Newtonian/celestial pair forces retain their explicit pairwise ownership. Entity
selection does not create a gravity source or move authored fields.

## Authoring and lifecycle

Inspector **Add Component → Gravity selection** exposes uniform acceleration or
an existing gravity source. Remove the component to restore spatial routing.
Sources are normal Gravity region entities; no new asset or identity format.

The optional fields serialize normally in scene/named-scene/prefab data. Existing
prefab, duplication, template and region remapping remap source identities.
Modern saves capture runtime intent and rebuild sources in a fresh world. Retained
streamed regions restore references using fresh runtime identities. External
selection pins a source region until cleared; it does not grant attachment.
Stop/reload restores authored settings. Stale JS owners/sources fail safely;
invalid writes are atomic and identical writes do not repeatedly wake bodies.

Canonical fingerprint schema remains 5: only non-default selections contribute a
new tagged extension. No save archive participant/version was added. Uniform
vectors are explicitly world-space; if content is relocated into a rotated frame,
its author must express that intent in the target world frame.
