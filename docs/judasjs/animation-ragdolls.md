# Animation, pose layers and articulated ragdolls
<!-- judas-feature: 2.6.0-alpha.1 | Opt-in | Check support and request a guarded motor return | #guarded-recovery -->

[Index](../JUDASJS.md) · [Physics/joints](physics.md) · [Character](character.md)

Judas owns skeleton/pose infrastructure. Clips, physics and future producers
contribute to a resolved pose; no producer owns bones permanently. JS controls
WHY playback/physical transitions occur; it cannot access raw pose arrays or GL.

## Animation

See the [animation-workflow timeline and root-motion workflow](../ANIMATION_WORKFLOW.md) for
event authoring, fixed-step sampling, blend policies, persistence and limitations.

`advance(seconds)` returns an `AnimationSample` during `fixedUpdate`, once per
tick, then pauses automatic advancement. `sample` reads the last completed sample.
Both use model-local root motion and marker snapshots; JS decides gameplay.


`entity.animation` returns a facade/null. Its `entityId` is a plain opaque field.
`info` returns `{ready,playing,loop,speed,time,clip,clips,transitioning,
transitionFraction,error,joints,layers}`. `clips` are `{name,duration,events}` (seconds; marker records have `id,name,time,data`);
`joints` are stable hierarchy keys. `layers` contain only
`{id,clip,weight,enabled,additive}`, not all settings. Empty clips/error while async
asset loads: check ready. A facade's existence doesn't imply successful mesh import.

| Member | Behaviour |
|---|---|
| `clips`, `playing`, `time`, `layers` | Convenience detached info reads. |
| `speed`, `loop` | Read/write finite speed and boolean; speed may be negative (existing playback supports reverse). |
| `play(clip='')` | Named clip resets time/mixer; empty string resumes current playback. Unknown ready clip throws. |
| `pause()` | Pauses playback/mixer, true even if asset not ready. |
| `resume()` | Alias for `play()` with empty clip. |
| `stop()` | Reset through existing playback stop/rest pose; clears mixer. |
| `seek(time)` | Finite nonnegative seconds; sampling handles clip wrap/clamp. |
| `crossFade(clip,seconds=.3)` | Existing weighted shortest-path quaternion mix; interrupted contributors remain deterministic, zero duration immediate. Duration 0..3600. |
| `layer(id,settings)` | Add/update an ordered contribution; patch existing settings. |
| `removeLayer(id)` | Remove if present; true even absent when asset ready. |

Except pause/settings, commands return false while asset unavailable (not a queued
command). Validity checks still apply. Unknown clips/masks/settings throw once
ready. Up to 16 authored/runtime layers and 16 interrupted fade contributors.

`AnimationLayerPatch`: `clip`, `referenceClip`, `weight` [0,1], `speed`, `time`,
`referenceTime`, `enabled`, `additive`, `mask` (up to 4096 hierarchy keys). Missing
fields retain existing settings, or defaults for a new layer. New layers need a
valid clip; empty mask affects all joints. Masks affect local joints, not automatic
subtree expansion; parents/children compose normally. Updating the same clip
preserves its playback clock (including when supplying time); do not promise a
separate layer seek API. Enabled layers advance with the mixer; base loop/seek
controls do not automatically control each layer's clock.

Ordinary layers blend absolute sampled poses in insertion order. Additive layers
use explicit reference clip/time or rest pose, translation/rotation/scale delta;
not an arbitrary absolute clip treated as an offset. Stable joint keys aren't
humanoid assumptions. C++ exposes validated external sources used by ragdolls;
**no arbitrary external pose source/raw bone setter exists in JS**.
[Pose implementation/authoring](../ANIMATION.md).

## `Animation.rootMotion(clip, from, to, loop=false)`

Queries a named clip's extracted track independently of current playback/mixer.
Returns `{translation, rotation, extracted}` in model-local motion coordinates,
relative to the motion frame at `from`. Seconds may be negative; non-loop queries
clamp to the clip, loop queries compose whole cycles rather than teleporting back.
Finite times are bounded to +/-1e9 seconds and one million cycles. Unknown clip
returns null; unavailable animation or stale entity throws. A preserved/in-place
clip returns identity motion with `extracted:false`.

This does not sample a blended mixer's displacement and never moves an entity,
rigid body or CharacterMotor. Rotate the returned local translation by the
character's orientation before using it as motor intent. Collision resolution
still belongs to the motor. [Import/root policies](../MODEL_IMPORT.md).

## Ragdoll

`entity.ragdoll` returns facade/null for authored mapping. `id` is its opaque owner.
`active` boolean reports articulation. `enter()` activates from CURRENT resolved
pose, recent observed motion where available, returns true or throws. `leave(seconds=.4)`
captures physics pose, retires bodies/constraints, and visually fades back to
animation; duration 0..3600, zero immediate. `enabled` is setter-only (read undefined).
`body(jointKey)` returns mapped ordinary Entity or null; check validity before
force/impulse/query use. No built-in death/recovery/balance. The separate IK/physical-animation API below adds bounded physical pose drives.

`contactImpulse(joint, support)` returns the sum of positive normal impulses
from the mapped joint against the supplied support entity for sampled contacts
within 0.015 m. Zero means no qualifying load. An unavailable body or contact
sample returns `null`. Use a string joint key and a valid support entity.

Mappings and constraints are authored via ordinary scene/editor/prefabs; JS does
not construct mappings. joint joints/normal PhysicsWorld own articulation, pose-composition
resolves its physics contribution into the same skeleton. Owner translation
follows physical root; reference orientation/scale remain fixed. Mapped body
collisions are per-body, not owner-aggregate. Asset replacement/destruction/disable
cleans articulation; mapped transient entities are not independently saved.
**Historical animation–streaming-audio persistence limitation:** active ragdoll and mixer state were not persisted by legacy deltas. [save-slot slots](saves.md) now preserve active articulation and mixer state through the shared pose/physics path. Uniform positive mapped scale
only, no owner rigid collider. The legacy enter/leave API remains available; IK/physical-animation adds explicitly selected physical regions below.
See [mapping/lifecycle limits](../RAGDOLLS.md).

### `Ragdoll.receiveContactEvents`

Read/write boolean, default **false**. Opt an owner script into the existing collision-event
collision/trigger callbacks for its mapped bodies' contacts with external bodies:
`entity.ragdoll.receiveContactEvents = true`. An owner with unscripted transient
bone entities must both enable this flag and implement the callbacks on its own
script to observe a bone hitting ordinary unscripted ground. Alternatively author
`ragdoll.receive-contact-events true` through the normal named scene/prefab format.
This subscription is independent of animation/partial/active/passive pose authority.

Delivery preserves one event per actual body pair/phase; it does not aggregate
the whole articulation into one impact or assign gameplay meaning. `selfBody`
identifies the mapped body and `selfJoint` its stable joint key; `other` remains
the actual other body entity. `otherArticulation`/`otherJoint` identify an external
articulation when applicable. Wholly internal same-owner contacts are not forwarded
to the owner. Scripts on individual bodies retain ordinary collision-event delivery unchanged.

The current subscription is checked when observations are delivered. Toggling it
does not create synthetic enter/exit events or reset contact history: enabling it
while a pair is already touching can first deliver `onCollisionStay`. Nonboolean
writes throw TypeError. A stale owner throws ReferenceError; constructing a
facade for a live entity without a ragdoll mapping does not create one and access
throws TypeError. Event entity wrappers can become stale during delivery; test
their `valid` fields before using them. See [contact timing and fields](physics.md#collision-and-trigger-callbacks).

```js
// Methods on the script attached to the articulation owner:
start() {
  this.entity.ragdoll.receiveContactEvents = true;
}
onCollisionEnter(event) {
  if (!event.selfBody?.valid || !event.other?.valid) return;
  this.state.lastContactJoint = event.selfJoint; // durable string/null, not a handle
  this.state.lastContactBody = event.other.id;
}
```

## Resolved joint reads, visual sockets and limb IK

`animation.jointTransform(key, space='world', presented=false) → Transform|null`
reads the final pose-composition-resolved pose, including layers/IK/ragdoll physics. Missing/unready
joints return null; stale entity throws. Space is local (parent-relative), model
(skeleton-relative), or world (composed entity pose). Invalid space throws TypeError.
In presentationUpdate, presented=true interpolates the entity root exactly as the
renderer does. With IK/physical-animation enabled, joint-local poses interpolate the previous/current
fixed final pose too, matching sockets/skinning for that same presentation sample.
Legacy disabled-IK/physical-animation consumers retain their existing evaluated joint-local sample. Simulation reads never use presentation roots.

### Legacy two-bone position IK: `Animation.limb`

`animation.limb(id, settings) → boolean` adds/patches a two-bone contributor:
root/middle/end stable keys, world target/pole Vec3 positions, weight 0..1, enabled,
order 1..999. Up to 16, sorted (order,id), after clip contributions and before physical
pose at order 1000. Direct hierarchy and positive uniform chain scale are required.
`removeLimb(id)` retires it. Invalid settings throw; unavailable asset returns false.
Unreachable targets preserve bone lengths and retain an honest endpoint error;
straight/folded chains use the input bend or deterministic model-space fallback.
This legacy API is position-only: `target` and `pole` are `{x,y,z}` objects, and
it has no target-orientation field. For palm/sole orientation and coupled multiple
effectors, use [IK/physical-animation shared IK](#multi-target-full-body-ik), whose targets accept
both position and orientation. Shared IK still provides no automatic balancing or
dynamic bone-driving; physical drives are a [separate capability](#partial-physical-animation).
Authored/runtime settings persist; solver caches do not.

### Visual sockets

`entity.setSocket(target, joint, offset={}) → true` assigns a visual-only attachment.
Target is a safe animated Entity. Use `entity.clearSocket() → true` to remove the
attachment; `setSocket(null)` or `setSocket(undefined)` also removes it. Offset is partial local
position/rotation/scale relative to that joint. Reads are ordinary transform /
presentedTransform. Missing joints/invalid cycles/conflicting physics ownership
throw; no fallback to guessed clip or bind transforms. Target-first evaluation
handles chains, and normal prefab/stream/save reference remapping applies. Socket
owners cannot have bodies/motors/ragdolls/deformables: use physics joints for an
actual physical attachment. Asset replacement makes unavailable reads safely null.

```js
presentationUpdate() {
  const hand = this.entity.animation?.jointTransform('Hand', 'world', true);
  if (hand) this.marker.transform = {position: hand.position};
}
```

### Imported joint frames and observed motion

Ragdoll entry uses recent evaluated world-joint samples and their simulation sample
interval when available, plus entity motion. Body-free scripted transform changes
between samples therefore contribute observed motion; they are not proof of a
continuous physical trajectory. Presentation-only placement should not be treated
as authoritative velocity. Large/teleported deltas need project policy; authoring does not
add a get-up controller or change the existing motion-inheritance model.

## Multi-target full-body IK

`animation.configureIK(settings|null) → boolean` validates one complete configuration
before publication. Null removes it. `animation.ikTargets(targets) → boolean` replaces
all targets atomically; omitted targets are removed. Both throw TypeError for invalid
configuration or unavailable skeleton; these are not arbitrary raw-bone setters.
New configuration/targets become effective at the next fixed reference boundary.
`animation.ikStatus` is a detached latest-completed solve snapshot: `ready`, `enabled`,
`diagnostic`, `converged`, `iterations`, `solveMicroseconds`, `rootCorrection`, `targets`.
Before the first configured reference phase, targets are empty and converged is false.
`ready` means the model resource exists, not that every authored mapping/target is valid.

### Configuration tuples versus live vector objects

The IK/physical-animation batch configuration deliberately uses the same serializable tuple format
as its authored JSON: vectors are ordinary arrays `[x,y,z]` (`PoseVector`), and
quaternions are `[x,y,z,w]` (`PoseQuaternion`). These fields do not accept ordinary
`{x,y,z}` / `{x,y,z,w}` objects interchangeably. All components must be finite;
vector/quaternion arrays have exactly three/four components. Each indexed
validation error identifies the invalid target, chain or limit; no partially
accepted target batch is published.

| API / data | Spatial value format |
|---|---|
| `configureIK`: root bounds; joint-limit min/max/preferred; target position/offset | `[x,y,z]` |
| `configureIK`: joint-limit frame; target orientation/frame | `[x,y,z,w]` |
| `ikTargets`: position/offset and orientation/frame | The same three/four-component arrays |
| `ragdoll.setMode`: `placement.position` / `placement.rotation` | The same three/four-component arrays |
| `ragdoll.configurePhysical` | Region joint keys and scalar settings; no spatial vector/quaternion fields |
| `jointTransform`, `ikStatus.rootCorrection`, target `actualPosition` / `actualOrientation` | Ordinary detached `Vec3` / `Quat` objects |
| Ordinary transforms, motor velocity, physics vectors and legacy `limb` target/pole | Ordinary `Vec3` / `Quat` objects, as their signatures specify |

This exception does not change the [ordinary transform API](entities.md#entity).
Convert a snapshot explicitly when submitting a batch, for example after configuring
the `contact` chain (the marker is an ordinary project entity):

```js
// In fixedUpdate: choose an authoritative marker frame, not a presented pose.
const t = this.contactMarker.transform; // position/rotation are objects
this.actor.animation.ikTargets([{id:'palm',chain:'contact',space:'world',
  position:[t.position.x,t.position.y,t.position.z],
  orientation:[t.rotation.x,t.rotation.y,t.rotation.z,t.rotation.w],
  orientationWeight:1}]);
// Results remain objects, e.g. this.actor.animation.ikStatus.rootCorrection.x.
```

| Configuration | Meaning/default |
|---|---|
| `enabled` | Enable this shared pose solve, default true; disabled targets report disabled status. |
| `bodyRoot` | Required stable joint key; all chains descend from this skeletal root. |
| `rootMin`, `rootMax` | Model-space root correction bounds, metres; default ±0.2 on each axis. Must contain zero; each bound is at most 10 m. |
| `rootRotation` | Allow body-root rotation participation, default true. False disables it even when a chain names the root. |
| `spine` | Explicit participating ancestor joint keys; default empty. No inferred anatomy. |
| `chains` | Required `{id,joints:[root,…,effector]}` mappings. Ordered descendant paths; intervening unmapped helpers are retained. |
| `limits` | `{joint,frame?,min?,max?,preferred?,preferenceWeight?}`. Local rotation-vector radians relative to imported rest rotation in declared quaternion frame. Defaults frame identity, min/max ±π, preference zero/weight zero. |
| `targets` | Optional initial target array; default empty. |
| `iterations` | 1..96, default 64. A shared bounded solve, not one independent solver per limb. |
| `damping` | Positive numerical DLS damping ≤1, default .02; not a gameplay transition timer. |
| `positionTolerance`, `orientationTolerance` | Metres/radians, defaults .005 and .017453293 (one degree). |
| `orientationScale` | Metres-per-radian objective scale, default .25. |
| `maxAngularStep`, `maxTranslationStep` | Per-iteration radians/metres, defaults .22/.06; both bounded at 1. |

Each target is `{id,chain,enabled?,space?,position?,orientation?,positionWeight?,
orientationWeight?,offset?,frame?}`. IDs are unique and stable. Defaults: enabled,
model space, zero position, identity orientation, positionWeight 1, orientationWeight 0,
zero effector offset, identity effector frame. Weights are independent 0..1; zero
ignores that constraint. Position-only, orientation-only and combined targets work.
The offset/frame is the palm/sole/contact frame in the final effector's local space,
not necessarily the imported joint origin/axes. World targets use ordinary Judas
world coordinates: the fixed-origin local simulation frame used by entity transforms,
joint reads and physics queries, not absolute astronomical coordinates. Model targets
are relative to the entity's model transform.
World conversion subtracts the entity origin before the float solve. Positive uniform
entity/mapped-path scales are supported; singular/sheared/reflected participating
paths are diagnosed. Unrelated hidden zero-scale branches do not require inverses.

At most 12 chains/targets and 64 participating rotation joints. Position residuals
and quaternion-log angular residuals are weighted least-squares constraints solved
simultaneously. Target IDs sort deterministically; competing equal-weight constraints
receive equal objective weight. Joint/root bounds are projected with bounded monotone
line search. An explicit preferred bend supplies a small initial seed when correction
is needed; it is not an automatic gait or a guessed universal knee/elbow direction.

A target status is `reached`, `limited` or `disabled`, with `positionError` in metres,
`orientationError` in radians, and `actualPosition`/`actualOrientation` in model space.
Targets are value frames, not references that automatically track/pin another Entity.
A script forming support-relative targets checks that safe handle and removes the
corresponding intent with the next atomic batch when support disappears.
Disabled fields still validate. An unreachable/conflicting target gives a finite
bounded compromise and residual; it does not stretch bones, claim success or move
an entity. `rootCorrection` is skeletal pose correction only: no motor capsule,
root-motion track, support frame or dynamic body is secretly displaced. Each solve
starts from the current reference, so previous correction does not accumulate drift.

### Reference/final phase and composition

IK/physical-animation owners retain `CharacterMotor` as locomotion authority. In a fixed step:

1. Project fixedUpdate writes motor intent and target/configuration requests.
2. Opted-in motor motion resolves; clip/crossfade/layers and existing ordered limb IK
   produce the reference pose. New shared IK solves that reference once.
3. Physical pose drives sample the solved reference before normal PhysicsWorld steps.
4. Actual physical contributions resolve after IK; final pose feeds sockets/joint reads
   and skinning. Presentation interpolates output and never feeds drive forces back.

Ordinary layers retain insertion order. Existing limb/external sources retain their
`(order,id)` order below physical order 1000; the shared IK stage follows them. Physical
sources at/above 1000 follow the new stage, so IK cannot overwrite their actual pose.
IK/physical-animation disabled preserves legacy ordering/semantics. No solve occurs per camera.

Target writes made by a callback cannot make an earlier joint read see future physics.
If JS constructs a target from its own solved joint/socket, that is an explicit
previous-sample feedback choice; no native implicit dependency graph is evaluated.
Use fixedUpdate for authoritative targets. In presentationUpdate, request
`jointTransform(key,'world',true)` to compare to the same displayed pose.

```js
// Project chooses the contact; the engine owns the shared geometric solve.
actor.animation.configureIK({
  bodyRoot: 'Pivot', rootMin: [-.2,-.2,-.2], rootMax: [.2,.2,.2],
  spine: ['Vertebra0','Vertebra1'],
  chains: [{id:'contact', joints:['ShoulderA','ElbowA','PalmA']}]
});
actor.animation.ikTargets([{id:'palm',chain:'contact',space:'world',
  position:[1,1.8,-.2],orientation:[0,0,0,1],orientationWeight:1,
  offset:[0,0,.07]}]);
```

Mapping names here belong to the [Character Lab](../MULTI_TARGET_IK.md), not engine conventions.
Use `animation.info.joints` and the normal skeleton picker for another imported model.
Existing `crossFade`, `layer`, `limb` and visual sockets remain composable.

## Partial physical animation

`ragdoll.configurePhysical(settings|null) → boolean` assigns/removes settings on an
existing authored ragdoll mapping. It does not construct a second skeleton or physics
world. Settings are `{enabled?:true,regions:[…]}`; up to eight named regions.
Each region has required `id`, `joints` (1..32 existing mapped keys), optional `enabled`,
`stiffness` (default 30 N m/rad), `damping` (4 N m s/rad), `maxTorque` (20 N m magnitude),
`effortWeight` (1), `poseWeight` (1). Stiffness/damping/torque bounds are
10000/1000/10000; weights are 0..1. Later enabled region wins overlaps.

Drive targets are relative orientations derived through authored bone/body/COM offsets
and existing joint frames from the separate fixed animation/IK reference. Bounded
implicit PD torques affect normal rigid bodies; normal inertia, gravity, collisions,
joint limits and reaction torques decide the actual result. No dynamic-body teleport,
velocity replacement or hidden full-body root pinning is supplied.

The implicit response retains the full inertia tensor, including coupled axes;
effort is still capped by the authored `maxTorque`. Unchanged references permit
ordinary physics sleeping, which can retain a small residual pose error rather
than exact servo convergence. Meaningful target changes and physical impacts
wake the island through the normal physics path.

`effortWeight=0` removes active pose-restoring effort; constraints, authored passive
resistance and physical materials remain. `poseWeight` blends the simulated skeletal
contribution visually; a value below one is an explicit approximation whose displayed
pose can differ from collision geometry. Inspect `ragdoll.body(key).transform` for the
actual body and `physicalState.drives` for target error/saturation. A drive does not
imply that the body reached the requested pose. IK/physical-animation region drives alone provide no balance/get-up controller. The separately authored
[balance physical-balance task](#ragdollconfigurebalance-requestbalance-cancelbalance-balancestate-m77-candidate) supplies bounded native control.

### Guarded recovery

During a full physical fall or recovery,
`ragdoll.recoveryStatus(placement)` checks a proposed world-space motor root.
It never queues a return, chooses a pose or moves the actor. Use this after
your own posture, velocity and measured limb contact checks. For example,
inside a fixed callback with an already stable, upright actor:

```js
const r = this.entity.ragdoll;
const placement = {position: [x, y, z], rotation: [qx, qy, qz, qw]};
const status = r.recoveryStatus(placement);
if (status === "ready") {
    r.setMode("animation", {resumeMotor: true, placement, maxRecoveryDistance: 0.2, fade: 0.25});
}
```

| Result | Meaning |
| --- | --- |
| `inactive` / `pending` | Missing full articulation or motor, or an authority change is queued. |
| `blocked` | The return capsule, its path or the upward adjustment to the motor's skin distance is obstructed. |
| `no-gravity` / `misaligned` | No usable gravity at the candidate or its local +Y is not aligned with gravity-up. Use the actor's selected field or override. |
| `unsupported` / `steep` | No eligible surface within the motor support distance or the surface fails its slope test. |
| `ready` | Clearance and prospective support pass at query time. |

A malformed placement throws. The support sweep ignores sensors and the
actor's mapped bodies and respects motor layers, masks and tags. It does
not measure load, guarantee future support on moving geometry, check the
whole climb, or impose a travel limit by itself.

**Guarded return.** Set `maxRecoveryDistance` to the maximum allowed straight-line
distance in metres from the current physical entity origin to the requested motor
root. Choose it for your rig's origin and motor offset. Zero allows no translation.
The finite nonnegative limit requires a full rig, `placement` and `resumeMotor:true`.
Judas checks distance, clearance, the swept path, gravity alignment and walkable
support both on request and at the fixed step that transfers authority. Any
eligible support can qualify. A different platform may have moved into place.

An invalid or unsafe request throws immediately. A successful call only queues
the change. In a subsequent fixed callback inspect `r.physicalState`. Wait while
`pending` is set. If the mode remains physical, read `diagnostic`, reassess
the pose and leave passive bodies alone or explicitly release active drives.
A refused transfer preserves the physical rig, which continues to simulate.
Support may change again after transfer.

Omit the limit for the existing clearance-only return. Only a save containing
a pending guarded request writes physical-animation participant v3. Older
players reject that record. Current readers retain v1 and v2 support.

`ragdoll.setMode(mode,options={}) → boolean` queues an explicit authority request;
validate before publication, apply at the safe fixed boundary. Modes:

| Mode | Authority |
|---|---|
| `animation` | Ordinary animation/IK; physical bodies retire through a captured pose return. |
| `partial` | Selected regions dynamic/driven, remaining mapped bodies are animated kinematic boundaries; motor may keep locomotion. |
| `active` | Fully dynamic articulation, selected region drives active; root remains free. |
| `passive` | Same dynamic articulation/velocities with active effort removed. |

Options: `fade` seconds (default .2, 0..3600), `motorHandoff` (default false),
`resumeMotor` (false), optional `maxRecoveryDistance` (metres), and optional `placement:{position:[x,y,z],rotation:[x,y,z,w]}`.
Placement uses the [configuration tuples](#configuration-tuples-versus-live-vector-objects),
not a `TransformPatch` object with `Vec3`/`Quat` fields.
The `fade` option controls only the captured return toward animation, not active
drive ramping. Change `effortWeight` and `poseWeight` independently in fixedUpdate
when a project wants separate effort/presentation fades. Unselected partial-mode
bodies are non-colliding, non-querying kinematic boundaries; selected bodies retain
normal authored filtering. A fully physical request must explicitly relinquish a
conflicting motor authority. `resumeMotor`/`placement` apply only when requesting
`animation`; they use endpoint/recovery/path checks from the normal motor collision
contract and can be refused;
inspect `physicalState.diagnostic`. No automatic recovery alignment or get-up selection.
`physicalState` returns `{mode,pending,diagnostic,drives}` for IK/physical-animation authority; pending
is requested mode or null. Legacy `enter()`/`leave()` consumers use `ragdoll.active`: an
articulation created without IK/physical-animation configuration still has a default animation mode
snapshot and does not acquire IK/physical-animation authority semantics. Each drive reports `{joint,region,angleError,torque,saturated,sleeping}`:
angleError radians, torque N m. Configuration/mode failures throw TypeError; a later
boundary refusal leaves the prior coherent mode and records its reason.

A motor-driven kinematic boundary can exchange externally supplied work; its reaction
is not guaranteed to push the motor. Dynamic-to-dynamic reactions retain normal solver
semantics. Existing filters, queries and collision callbacks still see actual bodies.
`ContactEvent.selfBody`/`selfJoint` identify the receiving mapped body/key;
`otherArticulation`/`otherJoint` identify the other articulation/key when applicable.
For ordinary contacts, `selfBody` identifies the receiving entity; the articulation-specific fields are null. A destroyed body can leave an Entity wrapper with `valid=false`; unavailable identities are null. Owner forwarding requires the explicit [receiveContactEvents subscription](#ragdollreceivecontactevents). This is attribution, not an injury/event-gameplay system.

```js
actor.ragdoll.configurePhysical({regions:[{id:'arm',
  joints:['ShoulderA','ElbowA','PalmA'],stiffness:30,damping:4,
  maxTorque:12,effortWeight:1,poseWeight:1}]});
actor.ragdoll.setMode('partial');
// Later project decisions, not built-in bail states:
actor.ragdoll.setMode('active',{motorHandoff:true,fade:.2});
actor.ragdoll.setMode('passive',{fade:0});
actor.ragdoll.setMode('animation',{resumeMotor:true,fade:.25,
  placement:{position:[0,.05,0],rotation:[0,0,0,1]}});
```

Activation uses authoritative fixed reference/motion samples; first activation without
history uses existing owner motion and no invented preceding bone velocity. Active →
passive preserves velocities and does not replay an activation impulse. Asset replacement,
disable/destroy, streamed unload/adoption and scene transitions invalidate mappings/history.
Declared IK targets/physical settings and authority state participate in normal named
scene/prefab/save paths; disposable solve caches and GPU matrices are not serialized.
[Save ownership](saves.md) · [CharacterMotor](character.md) · [Physics](physics.md).


<a id="ragdollconfigurebalance-requestbalance-cancelbalance-balancestate-m77-candidate"></a>

## Ragdoll.configureBalance, requestBalance, cancelBalance, balanceState

Judas plans bounded physical corrections; game scripts decide whether to attempt
standing/recovery and whether to permit corrective steps. Configuration is explicit,
optional and inactive until requested. The original bounded mechanical rig envelope
and platform results are in [balance](../BALANCE.md). Subsequent [cold-save corrections](saves.md#joint-continuation-and-legacy-compatibility)
preserve physical continuation in new captures; old snapshots without that history
have a separate compatibility limit. These APIs do not provide a general humanoid
gait or recovery guarantee.

- `configureBalance(configuration | null)` replaces inactive configuration. Requires
  a ready animated ragdoll; active ownership must be cancelled first. Six unique
  skeleton keys identify two root → upper → lower → foot physical chains. Feet are
  boxes with explicit local contact patches and conservative clearance extents.
  `up`/`forward` are orthonormal **physical root-local** axes. Vector input accepts
  `{x,y,z}` or three-number arrays. Named scene field: `ragdoll.balance` (embedded JSON).
- `requestBalance('stand' | 'recover', {stepping=true, effort=true,
  motorHandoff=false})` queues the existing full-dynamic physical handoff and task at
  the fixed boundary. An enabled CharacterMotor requires `motorHandoff:true`.
  It does not resume the motor automatically. Configuration, topology, gravity,
  contacts, effort and finite deadlines can make a request fail.
- `cancelBalance()` stops balance joint actuation without moving bodies or resetting
  velocities. The articulation stays physical; ordinary `setMode`/`leave` remain
  separate explicit authority operations. A successful ordinary mode request
  cancels balance ownership. Shared IK target replacement and physical-drive
  reconfiguration reject during balance ownership; project clip/layer settings remain.
- `balanceState` is a snapshot of the **previous completed pre-step observation**:
  `task`, `status`, `pending`, `diagnostic`, `available`, COM/velocity/gravity/up,
  mass (kg), root height relative to observed support (m), upright dot, relative
  speed (m/s), saturated joint count, attempt/dwell/reference clocks (s), two
  supports, and step state. Supports include safe entity handles, actual contact
  point/normal, support point velocity, previous solved normal impulse (N s), and
  bounded contact count. No ray hit grants support. `step.landing` is a planned
  world-space body-origin reference, **not** an achieved contact; it is null when
  its supporting body is unavailable. `foot` is chain index 0/1 or null. Observations
  are unavailable until reacquired following restoration.

Balance settings use SI metres, seconds and radians: stiffness N m/rad, damping
N m s/rad, maxTorque N m; positionResponse rad/m, velocityResponse rad s/m.
Defaults: stiffness 800, damping 80, maxTorque 150, positionResponse .8,
velocityResponse .3, maximumLean .25; leg/trunk lean fractions 1;
plantedOrientationWeight 0 (physical contacting face) through 1 (authored upright foot orientation);
standingHeight 1.2, tolerance .18, standingSpeed .16, dwell 1, attempt 15,
initial reference fade 3; per-body gravity direction coherence .96; step trigger .18,
reach .4, height .18, reference duration .7, touchdown tolerance .12; load fraction .6,
patch-radius fraction .75, transfer deadline 2, maximum landings 3 (cap 8).
Near-equal support impulses (within .1% of their sum) use stable authored chain
order for the discrete swing choice; meaningfully lighter support still wins.
Foothold filters use classification numeric masks (`includeLayers`, `excludeLayers`,
`requiredTags`, `excludedTags`); omit includeLayers for all layers. Queries reject
sensors and ignore the entire physical articulation. Author exact masks in JSON;
JavaScript numbers cannot represent arbitrary 64-bit mask integers exactly.

No owner gravity override is inherited implicitly: each physical bone uses its
ordinary entity gravity selection. Gravity, support normal and a reference frame
remain separate. A game script fault leaves an explicitly native-owned task running;
entity/component destruction, disable, cancellation or authority change retires it.
The final pose uses the ordinary pose-composition physical contribution at full weight while
balance owns actuation. Selected references never overwrite physics or skin matrices.

A separate `setMode('animation', {placement, resumeMotor:true, fade})` may follow
measured standing. Existing capsule placement/path checks can refuse it; refusal
leaves the physical task intact. Root velocity inheritance is the existing handoff
policy, not a claim of whole-articulation momentum conservation.

`ragdoll.balanceDiagnostics` toggles collider/COM/contact/foot-plan lines only.
It requires an authored balance configuration and changes no physics. At most 128
native balance participants are admitted per world. Cancel/reconfigure or destroy
the owner to retire its record; unrelated animation layers remain untouched.
