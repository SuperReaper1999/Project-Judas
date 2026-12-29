# Vehicles / Wheels V2

Wheels and powertrains are part of the native runtime. See the
[qualification matrix](DEVELOPMENT_READINESS.md) and
[platform support matrix](ALPHA_SUPPORT_MATRIX.md) for the scope of release
claims. MK2 remains the only rigid-body solver. Vehicles are ordinary editable
entities, wheels and mechanical graphs; there is no required vehicle-controller
component or four-wheel layout.

## Create and drive

Open a project, then use **Create → Vehicles** (also available in hierarchy creation) to add a car, truck, bus or unpowered trailer. The root is a dynamic compound chassis. Wheel children own suspension and scalar rotational state; their tread children are presentation meshes. Powered presets attach an editable `Assets/Scripts/VehicleDriver*.js` and add logical throttle, steering and brake bindings if absent. Existing bindings are preserved. Creation rejects scaled parent chains; dimensions belong in the assembly/component settings rather than inherited non-unit scale.

W/S drives; the opposing pedal brakes until released, then a new press selects reverse. A/D steers and Space brakes. These defaults are project JavaScript, not engine behaviour. The exact unmodified project-starter camera is disabled when adding a powered preset; custom cameras remain yours to manage. Multiple attached drivers can compete for camera/input: disable their `driving`/`camera` properties or supply a project-owned vehicle-selection controller.

The editable example is `projects/vehicle_v2_workshop/Vehicle_V2_Workshop.judasproj`. Its selection controller demonstrates a combustion/clutch/gear/differential car, independent electric multi-axle drives and an ordinary MK2 ball-joint trailer. The generator refuses to overwrite an existing project.

The [Construction Crawler Yard](../projects/construction_crawler/README.md) uses two reversible electric sources, each geared to three fixed road wheels. Independent left and right levers produce turns through contact scrub. The visible belt loops are cosmetic. The six discrete wheel patches supply the ground forces.

### Sampled belt yard

Create an independent variant with `python3 tools/vehicles/create_belt_yard.py /tmp/belt-yard` and open `/tmp/belt-yard/Belt_Yard.judasproj`. It starts over two yellow crossbars, 5 cm across and 3 cm above the yard. **On bars** counts how many of the six suspensions carry load on those bars. Expect 4/6 at rest, then 0/6 once clear. Hold W and Up to drive forward. Use W and Down or S and Up to pivot, and Space to brake. K saves and L loads.

The four end wheels carry one optional contact station each, halfway toward the adjacent middle roller. Each station casts three rounded probes across the belt width. Its beam witness and the roller tread compete for the same suspension and friction budget. The roller has priority on a shared plane. The selected point applies force to both bodies, and the same side drive transmits traction at the roller radius.

The `construction-crawler-belt` gate removes the working floor to isolate the contacts. One off-centre crossbar takes load while the carrier pitches. Two crossbars alone support its weight at rest. Driving beyond those discrete stations can leave the chassis without suspension support. The model covers sampled lower-run contact only. A continuously supported belt, track tension, sag and individual links are outside its scope.

The [Crawler Haul Course](../projects/crawler_haul_course/README.md) is a ready-to-play project using these stations. Its signed tread motion follows each bank's physical roller phase. Drive the 3% grade using WASD, or press M to select the original independent levers.

## Authoritative responsibilities

| Owner | Responsibility |
| --- | --- |
| MK2 | Chassis/ground poses and momentum, collision, CCD, ordinary joints and sleep islands |
| `vehicles/WheelContact.cpp` | Finite-width support discovery and static sleeping-support cache |
| `vehicles/WheelSolver.cpp` | Accumulated suspension, bump-stop, brake and combined tyre constraints |
| `vehicles/VehicleRuntime.cpp` | Batch preparation, symmetric iterative sweeps and MK2 substep callbacks |
| `Wheel.cpp`, `WorldWheels.cpp` | Validation, durable wheel state, ownership and derived visual publication |
| Existing powertrain modules | Combustion/electric/custom sources, shafts, clutches, gears, differentials, brakes and bearing reactions |
| `authoring/VehicleAssembly.cpp` | Transactional ordinary-scene assembly generation |
| Editor vehicle creation / component Inspector | Presets, editable components, live telemetry and debug overlays |
| Game scripts | Inputs, gear-selection policy, cameras, entry/exit, fuel, damage rules and gameplay |

Wheels and powertrain links can reference physical carriers in an authored
fracturing or connected section assembly. See
[deformable authoring](DEFORMABLES_V2_AUTHORING.md#connected-vehicle-hulls).
The wheel system does not implement continuous same-impact deformation of a
single chassis collider.

## Contact and suspension

Mount position/orientation are relative to the chassis **authored pivot**, or selected rigid part. They are not centre-of-mass coordinates. Local suspension points down −Y; the axle line is X; positive scalar spin about −X rolls toward −Z. No world-up assumption is made.

The tread proxy uses three lateral tracks and five rounded circumferential probes per track. Supporting-normal filtering happens inside mesh triangle selection, so a nearer vertical wall cannot hide a valid floor in the same mesh. Discovered patch planes receive analytic circular-tread refinement; equal-height witnesses on one body form a resultant patch. Width matters for raised/narrow supports.

This is a bounded finite-width support approximation, **not full cylinder CCD or a separately colliding wheel rigid body**. Chassis CCD remains MK2's responsibility. Fast lateral wheel-only impacts, very narrow obstacles between samples and rapidly moving supports need application-specific assessment. Wheel meshes do not define tread collision.

Spring compression/rebound uses a compliant backward-Euler unilateral row. `reboundRatio` multiplies damping only while extending. Minimum travel adds a unilateral bump-stop impulse when a meaningful non-overlap gap exists. Initial-overlap casts do not invent penetration depth or teleport the chassis. Unsprung translational mass is included in chassis mass; scalar wheel inertia is configured separately.

Geometry/source preparation occurs on four native vehicle intervals per fixed step. Chassis, wheel and shaft constraints then iterate together through MK2's velocity-coupling interface. Source torque and brake capacity are integrated once per vehicle interval, not once per solver sweep. Wheels use canonical physical-layout ordering and symmetric sweeps. Sorting alone is not the order-independence test: the regression also reverses deliberately unsorted constraint sweeps.

## Driving policy and trailer layouts

The editable driver uses W/S as opposing pedals: pressing S during forward travel
applies service brakes; keep holding it to remain stopped. Release and press again
to select reverse. W behaves symmetrically while reversing; Space is an explicit
service brake. Releasing the accelerator coasts. This is project-owned input policy,
not a change to native torque APIs or a hidden velocity/yaw constraint.

A freely following utility trailer needs an appropriate axle layout. The Workshop
uses a rear tandem at local Z=0.175 and 0.825 m, rather than a fixed car wheelbase
at ±0.95 m; service brake torque is sized separately for its 900 kg and the tractor's
700 kg. The editor's unpowered trailer preset uses one axle; an unhitched single-axle trailer needs a drawbar support to stand independently. Widely separated fixed
trailer axles scrub strongly in turns; use a steerable bogie if that layout is needed.
Real jackknifing remains possible under excessive reversing or insufficient grip;
no artificial articulation limit or anti-jackknife rotation lock is applied.

The [Vehicle V2 Workshop](../projects/vehicle_v2_workshop/README.md) provides the editable towing example.

## Single-track steering on a level road

[Single Track Ride](../projects/single_track_ride/README.md) is the keyboard-playable project. Hold W to accelerate, use A/D to steer and S or Space to brake. The chase camera and HUD show the bike banking, losing tyre support and coming to a stop.

The [headless bike project](../tests/fixtures/single-track/Bike.judasproj) carries a 75 kg frame and rider on two 35 mm-wide tyres mounted 1.4 m apart along the chassis centreline. To try the controller in a project, attach [rider.js](../tests/fixtures/single-track/Assets/Scripts/rider.js) to the dynamic chassis and bind its `front` and `rear` entity properties to the respective wheel owners. The example uses +Y up, −Z forward and a stationary level road.

Above 1.2 m/s the rider measures chassis roll and roll rate and steers the front tyre into a lean, up to 0.55 rad. Both tyres must report positive contact load. The first fixed update after either loses support releases steering, drive and brake. Clearing `assist` disables steering feedback and brake modulation while retaining cruise and full service braking.

During assisted forward travel above 1.2 m/s the rider adjusts a held rear brake once per fixed tick. It halves the previous torque for braking slip below −0.06, otherwise eases by 15% above 95% combined grip use and reapplies 1 N·m below 85% use, up to the requested torque. This leaves room for lateral tyre force and can lengthen stopping distances. The limit is saved with the rider and clears on brake release. The `single-track-steering` gate changes road friction from 0.9 to 0.02 and back during braking in both turn directions and checks an unassisted skid as a control.

The rider ramps in the requested heading rate from 1.2 to 2.2 m/s. It also scales back roll-rate feedback below 2.67 m/s because converting a lateral acceleration to steering divides by speed squared. Full cruise feedback at walking pace made the front wheel alternate between opposite steering limits. There is no stationary balance aid.

| Rider property | Default | Effective range |
|---|---|---|
| `cruiseMps` | 3.2 m/s | 2.5–9 m/s, with rear drive limited to −20 through +28 N·m |
| `maxTurnDegPerSec` | 6°/s | 0–8°/s desired heading rate |
| `rearBrakeNm` | 24 N·m | 0–32 N·m of rear service brake |

From another behaviour, send a fixed signal to the **chassis entity**. A numeric `bike.heading` request is an absolute bearing on the level road, clamped to ±20° about world −Z. Positive bearings point toward +X. The rider turns heading error into a bounded desired yaw rate, uses forward speed to request an inward lean, and steers through the native tyre contacts. As heading error closes, the bike straightens along the new bearing. Before the first request, steering uses roll feedback alone.

```js
// Each line is a separate command from a live callback at the chosen time.
signals.send(rider, 'bike.heading', 15);
signals.send(rider, 'bike.heading', 0);
signals.send(rider, 'bike.brake', true);
```

Import `signals` from `'judas'`. Sending `false` for `bike.brake` releases the brake and resumes cruise. Accepted heading and brake values live in saved script state. On restore, the rider subscribes again and waits for both physical contacts to rebuild before issuing effort.

To run the timed demonstration, attach [course.js](../tests/fixtures/single-track/Assets/Scripts/course.js) to an empty entity, bind its `rider` property to the chassis, and set `heading` to +15 or −15. The original `single-track-balance` gate tests straight riding, assisted and unassisted disturbances and road-edge loss. The `single-track-course` gate checks both turns, the parallel exit lane and service braking, then compares a separate process restored mid-turn with uninterrupted travel.

The `single-track-steering` gate uses the playable project's key map to turn left and right from rest, coast through a slow turn and steer at cruise. It checks the published front axle angle each tick, tyre loads, chassis clearance, forward speed and the actual turn.

The `single-track-speed` gate lengthens the fixture road and holds each cruise setting for a straight approach. It applies a ±9 N·m·s roll impulse, gives the rider five seconds to recover on its original heading, then requests a ±15° heading for five seconds, a parallel exit and the 24 N·m rear brake. It checks each direction, both live tyre loads on the road and chassis contact on every fixed step through the first speed below 0.06 m/s.

| Authored cruise (m/s) | Measured straight speed (m/s) | Peak turn bank | Braking distance (m) |
|---:|---:|---:|---:|
| 4.5 | 4.43 | 2.8° | 9.7 |
| 6.0 | 5.93 | 4.0° | 17.3 |
| 7.5 | 7.43 | 5.3° | 27.2 |
| 9.0 | 8.93 | 6.9° | 39.2 |

These measurements use the level fixture, its original grip and a 6°/s desired turn rate. Allow additional road for acceleration, turns and a stopping margin. The crest project below tests a specific graded road. Sharper turns, rough terrain and sustained stationary balance are outside these measurements.

### Climb, crest and crossfall

Open **Single_Track_Crest.judasproj** in the Single Track Ride example to use the same rider and keyboard bindings. Two static collision boxes meet at the amber stripe. The first climbs 3%. The second descends 3% with a 1.5% crossfall rising toward +X. Gravity stays vertical. The wheel friction is 1.05 and each road collider has friction 0.70. This project authors the existing rear brake at 32 N·m.

The `single-track-crest` gate launches uphill from rest, checks each wheel's live contact normal and crosses the crest with the front tyre on the descent while the rear still carries weight uphill. After separate left and right 15° requests, the bike travels parallel to the road in its new lane. From 3.52–3.53 m/s the rear brake brings it below 0.15 m/s in 5.87–5.90 m with both tyres loaded. This endpoint measures near-stop braking. Holding the brake on the crossfall can still let the stationary bike tip. A mid-turn slot restores into a fresh world and rebuilds its two downhill contacts.

The same course and cold-restore checks also passed at road friction 0.20. At 0.035, the same bike still made the turn but took about 10 m and hit the frame before reaching 0.075 m/s. At 0.001 it rolled backwards 1.28 m in the first five seconds under throttle. These are discrete surface tests. A launch directly on the combined 3% climb and 1.5% crossfall also missed its heading at 0.70. The playable route gives the bike a straight uphill launch before introducing crossfall.

## Tyres, drive and sleep

The two tangent rows share a Coulomb disk, with coefficient `sqrt(wheelFriction * groundFriction)`. Running response uses load-scaled `longitudinalStiffness` and `lateralStiffness`; low-speed contact uses static grip. Slip can exceed available grip. No hidden driving aid, artificial energy clamp or vehicle pose integrator is applied.

Drive/brake and tyre impulses include the scalar rotor, chassis bearing reaction and dynamic-ground reaction. Kinematic surfaces provide prescribed point velocity; static/kinematic chassis cannot be physically driven by wheel forces. Ground friction is the collider's physical material, not an automatically generated per-pixel terrain-paint material.

Wheel support participates in MK2's existing island anchoring and wake graph. Quiet supported chassis can sleep naturally. Drive effort, lost/changed support and moving ground wake them. A sleeping static-support cache checks nearby membership, body identity, pose and immutable geometry each interval; dynamic/kinematic or compound candidates use fresh tread queries. It does not pin terrain pages or keep stale contact handles in saves.

## Editor and scripting

The Wheel Inspector exposes tread dimensions, suspension travel, stiffness/damping/inertia, collision filters, friction and an expandable tyre/rebound group. Live telemetry shows support, sleep, travel, load, rpm, slip, grip and actual tyre impulses. Existing collision/contact debug overlays draw tread rings, suspension and support force arrows. Arrow length is display-scaled only.

`entity.wheel.settings` reads configuration; `entity.wheel.configure({...})` changes validated settings. `entity.wheel.set({driveTorque, brakeTorque, steeringAngle})` holds commands. Torques are N·m, angles radians and angular velocity rad/s. `entity.wheel.state` includes `contact`, `point`, `normal`, `contactEntity`, `normalForce`, `length`, `angularVelocity`, `angle`, longitudinal/lateral slip and impulse, plus `sleeping`, `slipRatio`, `slipAngle`, `gripUtilization` and `diagnostic`.

Powertrain `.settings`, `.state` and `.set({sources,links,brakes})` remain authoritative. See [powertrains](POWERTRAINS.md), [JudasJS wheels](judasjs/wheels.md) and [the editable driver](judasjs/examples/vehicle-driver.js). Pure scene authoring uses `JudasVehicles::CreateAssembly`; layouts support 1–16 axles and explicit driven-axle indices. More complex steering/gearing policies belong in project scripts.

## Persistence, platforms and limits

Modern SaveService participants preserve authored settings, commands, chassis state, wheel spin/phase and actual powertrain momentum. Geometry contacts, solver lambdas and support caches are derived and rebuilt. A true writer/reader process test compares the resumed driven trajectory, wheel phase and rotor momentum against uninterrupted execution. Ordinary entity/reference ownership supplies streaming dependencies; origin shifts preserve local physics/visual relationships.

The implementation has no new graphics-backend dependency. Qualification on Linux does not certify Windows, Android, browser hardware or cross-platform bit-identical determinism. Consult [development readiness](DEVELOPMENT_READINESS.md) for executed platforms.

Deliberately deferred: general motorcycle balancing, full wheel gyroscopic transport, traction/stability aids, native vehicle replication, deformable tyres and continuous deforming single-chassis crash response. Reusable joints support trailers and articulation; heavy-machine tracks/hydraulics and aviation/boat dynamics are separate capabilities, not automatically provided by wheel presets.
