# Native delivery

A Linux export proof using an ordinary class based on Carnage's delivery
controller (game commit 716a31b). A parcel launches six metres off-centre.
Its fixed controller steers toward the centreline, passes the orange checkpoint and stops at the green dock under physics.
The scene has seven slots and ten registered scripts. Delivery steers
the parcel. Guide steers a blue beacon toward the checkpoint at x = −2.5,
z = −21. Both import the same function from `steering.js`, with Guide
using a local alias. Guide searches the read-only stops and profiles
in `route.js` with `find` and `findIndex` for its target and steering gains. The guide imports vector
construction, addition, scaling and length from `vectors.js` to compute
its next velocity and checkpoint distance each tick. None of the classes
needs a compiler marker.

Delivery also exports Carnage's walkSupports and resolveVehiclePedals.
Guide imports them, latches the opposing pedal direction in nested state
and checks a three-node support chain. On tick 157 the rebound removes
the root, both dependent nodes drop in order and Guide corrects its lane.
The launcher comparison uses this small graph. The separate Node/V8
differential driver checks the intact 608-part yard plus each single
removal. All 609 cases matched, including 244 cases with drops and
640 total released nodes. All 80 consecutive pedal samples matched.
The source functions came from workshop.js (716a31b) and vehicle-driver.js
(eab98f8). Only the export declaration changes for the support walk.

The two parcels each run a byte-identical copy of Carnage's
`Game/Assets/Scripts/contact.js` (game commit 43bc352). Guide reads
the main parcel's velocity from the world and subscribes to `yard.contact`
on start and restore. The rebounding parcel (4005) produced impulse 2160
and a script-computed speed of 9.6. Guide observed it on fixed tick 157
and shifted its target by 0.0096 m. The stopping parcel (4003) produced
impulse 1200 and zero reported speed, so the same callback suppressed it.
These are the velocities presented to scripts after contact response.

An earlier run diverged on reload frame 71. The native slot retained a
subscription that QuickJS only established at start. Native restore now
uses its own authored subscription, with no subscription by default.
The regression checks both generated forms and compares the subscribed
version through the launcher.

The delivery slot overrides stiffness
from 4 to 9 and uses the damping default of 6. The class persists elapsed
time and two flags alongside a nested steering offset and tick count.

## Reproduce

Prepare a [compiled Linux build](../../docs/judasjs/compiled-projects.md)
and choose a fresh directory for the package and evidence. Run the game
with the launcher in its package. Use a writable copy of the project in the
editor. To repeat the automated Delivery chain, point `launcher` at a script
that starts `./Impact/judas` on Vulkan from its own directory.

```sh
python3 tools/workspace_storage.py run -- "$b/judas_export" projects/native_delivery/Delivery.judasproj "$destination/Impact"
python3 tools/workspace_storage.py run -- python3 -Bu projects/native_delivery/Tests/parity_report.py \
  "$b" "$launcher" "$scratch" "$evidence" --cases chain
```

To check the unchanged game from a fresh save, copy `$launcher` beside
an `Impact` export, then pass it to the proof. Use the evidence directory
printed on the first line as `$run` for the second command.

```sh
tests=projects/native_delivery/Tests
python3 tools/workspace_storage.py run -- python3 -Bu "$tests/prove.py" "$destination/PlayVulkan.sh" "$scratch"
python3 tools/workspace_storage.py run -- python3 -Bu "$tests/compare_source.py" "$b" "$run" "$launcher" "$scratch"
```

The comparison exercises the fixed export and source player, both compiled.
The [full comparison](../../docs/judasjs/compiled-projects.md#paired-engine-behaviour-and-language-coverage)
checks recorded gameplay results from before retirement as well. The runs
and prototype commands below are historical. They describe the previous
engine and archived evidence, including the old fixed-slot profiles.

## Recorded Linux run

Engine base 4bb65e12, 1280×720 Vulkan, X11, GTX 970 driver 580.196.07.
The launcher used the same PlayVulkan.sh as Carnage with the delivery
package installed beside it. All six processes reported zero JSON
contexts. The gate latched at tick 62.
The save retained steering tick 86, offset 0.45648366212844849, elapsed 1.433333408087492 and the checkpoint
flag. Reload restored the parcel at z = −25.199890. At tick 232 the
parcel had stopped at z = −54 and the completion flag latched with the
timer frozen at 3.8666668683290482. Scene reload cleared progress.

The pause slot uses byte-identical copies of Beacon Grove's pause.js and
pause.judasui. The proof checks both against the source project. MenuStatus
uses the same document, sets the title, counts outer frames and observes
Resume independently of the pause controller. Each side of Retry recorded
one Resume click. The UI continued ticking while physics was paused.
Twenty outer frames at 0.033334 seconds produced 40 fixed ticks. An earlier
0.033333333 input rounded below two steps and produced 39 ticks.

The load trace for owner 675 records start, destroy, restore, destroy,
start and destroy. This covers the initial scene, disk reload and reset.
The menu trace records two fresh lifetimes. To repeat the separate keyboard
and exit check, run the Vulkan launcher with JUDAS_WINDOW_SIZE=1280x720
and JUDAS_TEST_SCRIPT set to the absolute path of Tests/quit.txt. Return
activated Resume, then clicking Quit ended both Delivery's native export
and Beacon Grove's mixed export on frame 25. The mixed Beacon Grove
control also ran Tests/menu.txt with the Delivery-only ENTITY line removed.

Clock runs on entity 4002 without a physics body or a velocity write.
Its private tick count is published to a shared numeric field before Guide
runs. The velocity probe reads 11 at tick 11 and 101 at tick 101, including
after a fresh process restored tick 86. Clock has no start callback.

In the preceding wheel checkpoint, Guide briefly used vertical velocity to report the remote chassis queries.
The exported wheelsOf, rotate and vehicleForwardSpeed functions match
Carnage's vehicle-driver.js. Of five children, four have wheels, including
one disabled wheel. The original QuickJS player and both rebuilt players
agreed on the first eight rows, covering IDs 4012, 4014, 4017, 4018 in
order, four wheels, zero children on a linked-only chassis, minimum mount
Z −1.25 and forward speed 2 m/s. Only the rebuilt pair covered the added
direct mount read (−2) and unfiltered count (5). The exporter rejected the
older player's revision for that repeat. Breakwater uses explicit fleet
IDs for its linked wheels. This fixture does not run the complete driver.

The first tick set lateral speed to −0.9. At save the parcel was still
steering with x = 0.439157 and lateral speed −1.039599. The dock
completion offset was 0.001230. All 988 harness rows and eleven PNGs
matched a QuickJS replay of all six classes in a mixed player.
Both exports used identical source bytes without an adapter.
In the input control, Delivery samples move_x on the jump press and
writes controls.lane in route.js. Guide reads it while jump is held.
At frame 120 the beacon was 0.884 m off its control trajectory after
the axis had returned to zero. The final difference after release was
0.035 m. The parcel followed its original path throughout.
The comparison covers visible motion and reported physics. The native
state trace is checked separately against its uninterrupted control.

To repeat after the native audit, use a matching mixed player and
exporter in `MIXED_BUILD`, the printed native evidence directory in
`RUN`, a Carnage `PlayVulkan.sh` launcher and an existing scratch directory.

```sh
python3 tools/workspace_storage.py run -- python3 "$P/Tests/compare_mixed.py" "$MIXED_BUILD" "$RUN" "$LAUNCHER" "$SCRATCH"
```

The Release player is 67,936,800 bytes. Its
`judas-native.map` includes these adjacent inputs (excerpt).

```text
LOAD CMakeFiles/judas.dir/JudasNativeScript.cpp.o
LOAD libjudas_native_engine.a
LOAD libjudas_profiler.a
LOAD libjudas_graphics_caps.a
LOAD libjudas_vulkan.a
```

The audit found StandaloneScripts.cpp.o and no QuickJS inputs or VM
symbols. The host exporter still uses QuickJS.

The initial package step failed to locate the UI font from the build
directory. Running the exporter from the engine root resolved it.
At tick 86 the guide restored its own count and distance of 1.78385149
while Delivery restored its separate five-value record. At tick 285
the guide was within 0.009 m of its target. In earlier controls, changing the shared helper
or rebinding the guide slot to the parcel class with incompatible
properties each stopped the player at startup with exit 1.

In the earlier data checkpoint the guarded mixed player exited 86 on a genuine QuickJS creation attempt.
Without the guard override, mixed Carnage passed both
450-frame launcher runs against the reference telemetry, 29 events and
seven screenshots, with its fixed instance enabled and disabled.

| Identity | SHA-256 |
|---|---|
| Native player | d297ec0ce312e0cbbbbf8e741d3165073da9acca6367bc8470b9b3974bf8962b |
| Delivery | 28bed5339244f9b8267137d881805fbd964588294ba7d36c2b9453497b56346b |
| Scene | 10e09590b91f749d2d640e2b5089b2bc293e126a2017d367c15442c2b93d3122 |
| Guide | 59e8ad9f4242f1d952c319db7f2d2d643c5aaa427364e0c54dc7237fcf9dc4bf |
| Contact | 70fa266ee608cbfc0d1c90ac3150ae6329da461b095b2c90a1e6828e21f20f34 |
| Route | afcfa103684c4577aa6eb87632d01b710ff877d00111d35d240e238c375e6a6a |
| Steering | 317fe06ea7c13c4db017c25de15bc8fe0c35c7969e953146c9c5e198c956ae29 |
| Vectors | 514e68406358bb110c624774763a162ee5cb38c8819b9476d7da9e7a859df90c |
| Axles | dcb29978ee51aeeeca80e9c86064cef306c70f6e8315863954a5c53b5ecac2dc |
| Clock | 5730853ffc31a0b3ef5157c9724bd0ab8d1f0e745583cc3f8a48d788a10f6c5a |
| Menu status | 8d62112cba54d5140e81f72fb4c2599e083d73f90700d29b490a146e20d972bb |
| Pause script | ca313911bc1801d66e7c1c38333885effbfa7b024bc609fbdc5582cf7dc11bdb |
| Pause UI | 57749f3b9c1cbdf234685a26243aacdfd72a63613719dc48f9708e97b9de1320 |
| Mixed player | 5a72e28573a77dd9d19ecfb8a175abdc5cd30c99cc1f14256f83b803d174e9bc |

Local evidence lives under build/carnage23/ui/delivery-ytucr18z
with the link audit and mixed controls in its parent directory. This is a
fixed-clock lifecycle check. No frame-rate or human qualification is implied.

## Resume a timed task after a full-world load

Copy [kiln.js](Tests/kiln/kiln.js) into your project's Assets directory,
register it and attach it to one enabled script slot. Leave the default
world save mode enabled. Each new instance spends one of two lumps of
clay in `start()`. Watch `this.state` in the script inspector. Shaping
takes 16 fixed ticks. Firing takes another 24 and awards one cup. Saving
after tick 24 should leave 16 ticks of firing on load. Time spent outside
the game costs no ticks.

The entity and slot identify the batch. The engine installs the saved JSON
after construction and calls `restore()` on the loaded instance. Keep the
constructor free of spending and reward logic. A fresh startup world may
run before a load request replaces it. Keep effects inside saved world
state to avoid duplicating external purchases or messages.

The six fields form a closed record. `kilnStatus` returns the first
failure in this order.

| Status | Check |
| --- | --- |
| `shape` | Object with exactly the six expected keys |
| `recipe` | Exact string `kiln.cup` |
| `version` | Numeric 1 |
| `phase` | `shape`, `fire` or `done` |
| `remaining` | Integer from 1 through the phase duration, or zero for done |
| `inventory` | One lump left and one cup only when done |

Valid records return `ok`. Restore rebuilds the transient running flag.
Invalid batches remain inert with their original state and log the owner
and reason. This is a task-level refusal after world load. It does not
reject the whole save, repair data or authenticate the inventory. Keep
the engine's normal content compatibility checks. Change the recipe version
when changing the meaning of a phase or its duration.

Every step finishes in one synchronous callback. No suspended function,
promise, closure or callback queue is saved. The example does not provide
general async resume, migration, progress-only saves or external transactions.

### Reproduce on Linux

Use a fresh directory outside the checkout and a Release build containing
`judas` and `judas_export`. Set up a working SDL graphics backend first.
The first command stages a small project, exports and audits the linked
player and checks the source host. The second runs the relocated player
with its own saved files. For an isolation check, hide the staged source
and checkout between commands on a disposable machine. Keep the packaged
script assets for the engine's content checks.

```sh
run_dir=$(mktemp -d)/kiln
python3 tools/workspace_storage.py run -- python3 -B projects/native_delivery/Tests/prove_kiln.py "$run_dir" --build build
cd "$run_dir"
python3 -B prove_kiln.py "$run_dir"
```

Each route saves during shaping, firing and completion and loads each slot
in a new process. The harness checks the uninterrupted timeline, the exact
restored state and subsequent callbacks, and the rejection and immobility
of eleven invalid batches. The negative fixtures use ordinary valid JSON
in the same project so they reach the script's own validator.

## Save service replay

The replay stages a temporary Delivery project with a new save identity,
the original 2D Traversal controls, input map and help document. It uses
Delivery's moving parcel as a restoration check. No original asset is
edited. The staged project does not contain Traversal's two playable scenes.

1. Run `python3 projects/native_delivery/Tests/stage_saves.py "$GAME"`
   with an unused directory under the guarded build tree. Use the same
   staged project for both exports.
2. Follow the native build steps above with `$GAME/Delivery.judasproj`
   and an unused package destination `$NATIVE/Impact`. Audit the link
   before reconfiguring. Export the same project with the ordinary mixed
   player into `$MIXED/Impact`. Each parent directory should contain the
   same PlayVulkan.sh launcher running ./Impact/judas.
3. Run the following from the engine root. Set RUN to the new evidence
   directory printed by the first invocation. The reference argument
   reads telemetry and screenshots only.

```sh
T=projects/native_delivery/Tests
python3 tools/workspace_storage.py run -- python3 "$T/prove_saves.py" "$NATIVE/PlayVulkan.sh" "$EVIDENCE"
python3 tools/workspace_storage.py run -- python3 "$T/prove_saves.py" "$MIXED/PlayVulkan.sh" "$EVIDENCE" --reference "$RUN"
```

At engine base 09a118af, the GTX 970 Vulkan replay at 1280×720 matched
154 frame rows and three HUD images. A load of the missing traversal slot
produced the expected failed status and preserved gameplay. A save at
frame 85 completed, then a new process loaded the same backend's slot at
frame 3. The checkpoint and the next 24 frames matched the uninterrupted
trajectory. The trace reported queued and busy, then completed or failed
and idle. Negative controls rejected absent, unexpected and mismatched
boundary errors. Each invocation used a fresh XDG_DATA_HOME. Neither
backend read the other backend's save. This does not establish compatibility
with existing QuickJS saves or long-term request-token identity.

Local evidence is under build/carnage23/saves, in save-ui-actgmp_1 (native)
and save-ui-vxtign4h (mixed). The link audit found no QuickJS in the native
player. Exported player SHA-256 values follow.

| Player | SHA-256 |
|---|---|
| Native | ab6a6e6a5d867f0adcf523f02a6d339a93360f87b1dd532ca67cde6f2927dcff |
| Mixed | 72dddec772eab22e5fe7efe7775ecd1585ba32524751b8ddff054d9a15a7df0c |

## Spatial queries and patrol replay

Follow the save replay procedure above with a fresh staging directory,
using `Tests/stage_queries.py "$GAME"` in place of stage_saves.py. Use
the same staged project and save identity for both builds. Audit the
native link before rebuilding the ordinary player. The proof creates
a separate data directory for each invocation. Set RUN to the directory
printed by the first command.

```sh
T=projects/native_delivery/Tests
python3 tools/workspace_storage.py run -- python3 "$T/prove_queries.py" "$NATIVE/PlayVulkan.sh" "$EVIDENCE"
python3 tools/workspace_storage.py run -- python3 "$T/prove_queries.py" "$MIXED/PlayVulkan.sh" "$EVIDENCE" --reference "$RUN"
```

The 3D observer encodes results in its velocity. A sensor sits between the
origin and a solid box. With the owner ignored, the ray travels 9 m and
the sphere travels 8.5 m. The replay checks hit fields, layer, tag and
sensor filters, excluded bodies, overlap and local gravity. The original
attempt to put the planar patrol in this scene failed the physics domain
check. A jump action now loads a separate scene with Beacon Grove's
original patrol script and sensor, omitting its sprite. The test checks
the cosine velocity for 180 ticks, saves at frame 70 and loads in a
new process. Each player must reproduce its own checkpoint and next 110
ticks. The mixed replay also compares every telemetry row and one 3D
screenshot against the native run.

On engine base f771244f with the spatial changes, both PlayVulkan.sh
exports matched all 322 rows and the 1280×720 image on a GTX 970.
The native audit found no QuickJS link inputs. This automated fixed-step
test does not qualify frame rate, cross-runtime saves or the full Grove
project. Local evidence under build/carnage23/queries includes
link-audit.txt, physics-to8c8gmi (native) and physics-2poj77c_ (mixed).

| Player | SHA-256 |
|---|---|
| Native | 0e4cfac5ffabf1549ec13f9f6df8d90df0f2166698ce4764d6d216650c9a816f |
| Mixed | 6afcd349aa788d9a635d371db2efcee1f1a194e0b83dc9c225a210a00a156162 |

## Tilted platforms and quaternion helpers

Use the spatial query procedure with `stage_platform.py` and add
`--platforms` to both invocations of `prove_queries.py`. The second scene
uses Sprite Animation Workshop's two supports from rotated.judas, with
their original platform.js, colliders, transforms and property records.
The staging script omits the render components. The first scene also
runs Audio Lab's unchanged math.js from a test rotation controller.

The Linux GTX 970 Vulkan launchers matched 794 rows and a 1280×720
screenshot on engine base af53daa5 with the platform changes. The proof
checks the velocity of a rotated vector, a support moving along its own X
axis and a second spinning about its plane normal. Both supports matched
their uninterrupted run after loading frame 70 in separate processes.
The screenshot covers the spatial scene. The planar checks use telemetry.
Evidence is under build/carnage23/platform in physics-ah9exgpc (native)
and physics-honpv7sw (mixed), with link-audit.txt for the native binary.

| Player | SHA-256 |
|---|---|
| Native | f55e311167d6e02868b9decebe6a5669ab656dfb3a971f5ff9be49af95f7abc3 |
| Mixed | e6be73b43af477fdf69e9b1a08ffa7014347ca499179b432eb4b0bf50f4a52e0 |

## Full Hair and Fur Lab and frame scheduling

Use the two-player build procedure above with the unmodified
`projects/hair_fur_lab/hair_fur_lab.judasproj`. Audit the native link and
put each export in its own Impact folder. Run the two launchers as follows,
using the first printed directory for RUN.

```sh
T=projects/native_delivery/Tests
python3 tools/workspace_storage.py run -- python3 "$T/prove_showcase.py" "$NATIVE/PlayVulkan.sh" "$EVIDENCE"
python3 tools/workspace_storage.py run -- python3 "$T/prove_showcase.py" "$MIXED/PlayVulkan.sh" "$EVIDENCE" --reference "$RUN"
```

For the independent frame test, stage a fresh project using
`python3 projects/native_delivery/Tests/stage_frames.py "$GAME"`. Export
`$GAME/Delivery.judasproj` with both players and repeat the commands with
`--frames` added to each invocation. The new controller places its
update count, elapsed time, input edges, fixed tick count, presentation
count and interpolated X position in camera telemetry. It deliberately
moves the camera away from the parcel to make the counters observable.

Linux GTX 970 Vulkan results on engine base beeec1cc with frame callbacks
used PlayVulkan.sh at 960×540. The original showcase script and scene
matched their packaged bytes. Five screenshots and all 322 telemetry rows
matched between the players. The camera run took four fixed steps per
frame. Each player's new process loaded its own frame 35 save and matched
the performer at that checkpoint and the following 45 ticks. Only the
frame number and clock of the new process restart from zero. The first
local comparison incorrectly included this restarting frame number. The
test now checks the counter separately. The clock fixture produced two
matching 24-frame traces at half and double the fixed interval, with
12 and 48 physics steps respectively and exactly two input presses each.

Local evidence is in build/carnage23/showcase (showcase-bcnwyb39 and
showcase-ztk2qrjj) and build/carnage23/frames (frames-r3yrd39_ and
frames-1cz5ympl), each with link-audit.txt. These automated checks cover
gameplay and rendering under scripted timing. Frame rate, human testing,
cross-runtime saves and Editor Play remain unqualified.

| Showcase player | SHA-256 |
|---|---|
| Native | e8d27fc54e4fada4bf1efeb76b2526220cb586556ab497c90ca2f0b003eeb8b2 |
| Mixed | 298c2f99cc39f8faa124293c41dfb9d89107b8ec8f216a26d1327d067642d06f |

The boolean-state extension to the clock fixture uses two jump presses
to reverse and then resume forward motion. The input flag changes in
update and the derived motion flag changes in fixedUpdate. Both players
must produce velocities +1, −1 and +1 m/s at frames 3, 9 and 18, including
when an input arrives on a frame without a fixed step. The two 24-frame
runs matched on both players. Local evidence for this revision lives in
build/carnage23/flags under frames-z2itbyqd and frames-izbiugfd, alongside
the native link audit. The earlier frames directories describe the version
before the two flags were added.

The generated-binding revision adds a second slot with `Tests/spin.js`.
It samples centre of mass and sleeping state through a world handle and
mass and angular velocity through its owner. The parcel has mass 100 and
moves along X. Its angular velocity around Z grows by 1 rad/s per second.
The test checks the interpolated camera orientation against the integrated
angle, in addition to the clock and reversal assertions. All 48 rows
matched in the Vulkan exports. Evidence lives in build/carnage23/bindings
under frames-3gnfwi_1 (native) and frames-rcczft50 (mixed). The link audit
covers the native player. This replay exercises an awake dynamic body.

The planar record replay extends the tilted platform fixture with the
original Workshop player collider and a separate observer script. The
observer uses the capsule radius and upper endpoint, the platform vertex
count and one vertex coordinate to compute a speed of 6. It uses the
tilted normal to select an in-plane direction. The 3D rotation observer
checks that its body2D lookup is empty. The original platform script is
unchanged. This test does not run the full platform player controller.

The Vulkan launchers matched all 818 rows and the spatial screenshot.
Local evidence is in build/carnage23/planar under physics-wz2wid53 and
physics-7449avqq. The native link audit is in link-audit.txt. The case
covers box and capsule geometry, a spatial miss and two independent
same-runtime restores. Circle, convex and one-way chain behaviour still
need live comparisons.

### Planar movement controller comparison

Run from the repository root. Set `T=projects/native_delivery/Tests`
and use a fresh evidence directory and two fresh package directories.
Stage with `python3 "$T/stage_controllers.py" "$EVIDENCE/game"`. Use the
mixed and strict export procedure above with the staged
`$EVIDENCE/game/Delivery.judasproj`. Audit the native link before restoring
the mixed build. Both launchers must run their own `./Impact/judas`.

```sh
python3 tools/workspace_storage.py run -- python3 "$T/prove_controllers.py" "$EVIDENCE" "$NATIVE/PlayVulkan.sh" "$MIXED/PlayVulkan.sh"
```

The fixture uses Sprite Animation Workshop artwork, colliders, input map,
platforms and camera behaviour. It assigns the four byte-identical
movement modules to separate scenes. The Workshop copy runs on flat
ground, the traversal copy on a tilted plane, the tilemap copy in top-down
mode and the Beacon Grove copy above the moving platform. The fixture
selects scenes through an isolated UI script and omits the Workshop
animation subclass and playground logic. It verifies controller behaviour
and transitions, not complete exports of the four projects.

### Whole-project Tilemap Workshop replay

Use `projects/tilemap_workshop/Tilemap_Workshop.judasproj` directly for
both exports. No staging or script selection is required. Run the link
audit before restoring the mixed build. From the repository root run

```sh
python3 tools/workspace_storage.py run -- python3 projects/native_delivery/Tests/prove_tilemap.py "$EVIDENCE" "$NATIVE/PlayVulkan.sh" "$MIXED/PlayVulkan.sh"
```

Each player uses an independent disposable save root. The test walks
and jumps to the first star, saves on the crates, reloads in a fresh
process, switches to Village and back, then exercises the authored save
and load actions in separate processes. It compares script and scene
bytes, all recorded rows and seven screenshot pairs. Native tracing also
checks collection. The checkpoint must match exactly at reload. The
post-load physics comparison against uninterrupted play reports the
largest per-axis position delta over 25 frames and checks it stays below
1 mm. The two players must still agree exactly on every restored frame.
This does not test transferring saves between runtimes.

### Whole-project Sprite Animation Workshop replay

Export `projects/sprite_animation_workshop/Sprite_Animation_Workshop.judasproj`
unchanged with both players. Audit the native link before restoring the
ordinary build. Run from the repository root with a fresh evidence folder.

```sh
python3 tools/workspace_storage.py run -- python3 projects/native_delivery/Tests/prove_sprites.py "$EVIDENCE" "$NATIVE/PlayVulkan.sh" "$MIXED/PlayVulkan.sh"
```

The replay checks scene, script and sprite sheet identity, movement,
a timed event that moves the practice crate, all three scenes, and a
fresh-process restore of the game's own save. Native trace assertions
check the inherited state counters. The two runs use separate save roots
and compare every recorded row and nine screenshots.
