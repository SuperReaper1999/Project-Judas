# Constrain two bodies

Choose the free degrees of freedom first. Put both anchors at the same physical point, align the local frames and test with the motor disabled. Use a hinge for a one-axis stop. A Ball joint with rotational resistance still permits a complete turn.

In this local review build, hinge stops also respond to remaining travel after contact and at chronological impacts. This candidate has a material performance regression in a dense rig pile. Do not assume this behaviour in published 2.6 or rely on an exact angle clamp. Inspect the signed hinge coordinate during impact separately from total relative rotation.

Set `rotationalResistance` in N·m·s/rad to oppose motion on free axes. Zero adds no resistance. Ball uses three axes and a hinge uses its free axis. This is viscous drag without a target pose.

## Types and coordinates

- **Fixed:** three translational and three rotational restrictions.
- **Ball/socket:** three translational restrictions; unrestricted relative rotation.
- **Hinge:** anchors coincide and frame X axes align; rotation about X remains free.
- **Slider:** relative translation is restricted to frame A's X axis; relative orientation is fixed.

Frames are body-local quaternions. There is no universal world-up. Set the frames to agree in the intended initial pose. Anchors are metres in physical body-local coordinates; visual mesh scale does not scale them.

Hinge coordinate is the signed angle of frame B relative to frame A about A's X axis, in radians, wrapped to `[-pi, pi]`. Slider coordinate is B's anchor relative to A's anchor along A's X axis, in metres. Thus positive speed with A dynamic and B fixed moves A in the negative coordinate direction.

Hinge and slider support lower/upper limits, bounded speed motors and implicit springs/damping. Motor `maxForce` is torque (N m) for hinges and force (N) for sliders. Accumulated motor impulse is bounded by `maxForce * fixedDelta`. Springs target `rest` in coordinate units; stiffness/damping use the corresponding linear/angular units. Limits take priority in row order. A limit that is already violated (for example one enabled while the coordinate is outside its range) is corrected at no more than 0.5 m/s for sliders or 0.5 rad/s for hinges, rather than rebounding with a speed proportional to the violation. This is an iterative real-time solver, not an exact articulated dynamics solution.

## Authoring and lifetime

Add **Joint** in the entity inspector. Choose Body A, Body B or World anchor, anchors, frame rotations, type and settings. A separate owner entity can hold the joint. With Body B absent, anchor B and frame B are relative to the owner's authored transform at construction; they become a fixed world anchor. Use a static body reference if a body-local static anchor is desired.

Body participants remain Full fidelity while active. Disabling a participating collider deactivates its joints; re-enabling reactivates them. Destruction retires joints, and recycled body slots cannot revive handles. Teleports/enable changes clear warm impulses. Destroying an authored participant removes dangling joint components from the scene. Runtime owner destruction is synchronized at fixed script boundaries.

Prefab source IDs remap through the normal stable instance mapping. Joint settings use generic serialized-property overrides. Runtime `SpawnPrefab` creates ordinary bodies and joints after the complete hierarchy exists.

Canonical fingerprint schema remains **5**: a tagged `Judas.RigidJoints.1` extension includes all joint settings and references only for scenes containing joints. Existing no-joint fingerprints remain unchanged. Created runtime joint definitions use ordinary world-state entity serialization; references are preflighted before mutation. Under the original joint legacy-save contract, runtime motor configuration and warm impulses were transient. Modern save-slot slots preserve runtime enabled/limits/motor/spring settings and references; numerical solver caches are rebuilt. See [current save contracts](PERSISTENCE.md).

## JavaScript

```js
import {physics, world} from 'judas';
const joint = physics.joint(world.entity('31')); // owner entity, null if unavailable
if (joint?.valid) {
    joint.setEnabled(true);
    joint.setLimits(-0.8, 0.8);
    joint.setMotor(-0.5, 15);       // speed, maximum force/torque, enabled=true
    joint.setSpring(0, 15, 4);     // rest, stiffness, damping, enabled=true
    console.log(joint.state.coordinate);
}
```

Handles have monotonically assigned runtime identities. `valid` returns false after retirement; other stale operations throw a safe JS reference error. Invalid settings throw without applying changes. State exposes `active`, `enabled`, `coordinate`, `motorImpulse` and numeric type (fixed=0, hinge=1, ball=2, slider=3). Coordinate is sampled when constraint rows are prepared; it is not an extra geometric query after every pose change.
