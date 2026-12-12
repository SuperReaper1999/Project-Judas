# Native delivery

A Linux export proof using an ordinary class based on Carnage's delivery
controller (game commit 716a31b). A parcel launches six metres off-centre.
Its fixed controller steers toward the centreline, passes the orange checkpoint and stops at the green dock under physics.
The scene has five slots and eight registered scripts. Delivery steers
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
The launcher comparison uses this small graph. The separate QuickJS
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

From the repository root, use an existing configured Linux Release build with GNU ld
and the project's normal dependencies. Choose a fresh export directory.

```sh
B=build/native-delivery
P=projects/native_delivery
python3 tools/workspace_storage.py run -- cmake -S . -B "$B" -DCMAKE_BUILD_TYPE=Release -DJUDAS_NATIVE_JS="$PWD/$P/Delivery.judasproj" -DJUDAS_NATIVE_PACKAGE="$PWD/$B/package"
python3 tools/workspace_storage.py run -- cmake --build "$B" -j2 --target judas_native_export
python3 tools/workspace_storage.py run -- node tests/NativeProjectTests.mjs "$B"
python3 tools/workspace_storage.py run -- node tests/NativeMathTests.mjs "$B"
python3 tools/workspace_storage.py run -- node tests/NativeBufferTests.mjs "$B"
python3 tools/workspace_storage.py run -- python3 "$P/Tests/audit_link.py" "$B" "$B/package/judas"
python3 tools/workspace_storage.py run -- python3 "$P/Tests/prove.py" "$B/package/judas" "$B/evidence"
```

The test also accepts a shell launcher that runs this package. It creates
fresh XDG storage and compares a save process and a separate load process
with an uninterrupted third launch. The reset uses the scene service.
The trace records the restored row and tick count. The test checks all
285 state samples, both bodies’ positions and velocities up to the reload
boundary and the 32 post-reset samples. Screenshots and logs stay in
the printed evidence directory. Clear JUDAS_NATIVE_JS in the build cache
before building an ordinary player in the same tree.

## Recorded Linux run

Engine base 55163e31, 1280×720 Vulkan, X11, GTX 970 driver 580.196.07.
The launcher used the same PlayVulkan.sh as Carnage with the delivery
package installed beside it. All four processes reported zero JSON
contexts. The gate latched at tick 62.
The save retained steering tick 86, offset 0.45648366212844849, elapsed 1.433333408087492 and the checkpoint
flag. Reload restored the parcel at z = −25.199890. At tick 232 the
parcel had stopped at z = −54 and the completion flag latched with the
timer frozen at 3.8666668683290482. Scene reload cleared progress.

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
completion offset was 0.001230. All 888 harness rows and five PNGs
matched a QuickJS replay of all four classes in a mixed player.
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

The Release player is 67,912,128 bytes. Its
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
| Native player | bd69fbef81e2cd63f99791bee6e5f917bb921a415a9418ef58e9b34d9a2fd090 |
| Delivery | 28bed5339244f9b8267137d881805fbd964588294ba7d36c2b9453497b56346b |
| Scene | 4cbb89f6e6e70d080aea844beb69a92552ea90f2d1bb19bcf4a52bde56169f65 |
| Guide | 59e8ad9f4242f1d952c319db7f2d2d643c5aaa427364e0c54dc7237fcf9dc4bf |
| Contact | 70fa266ee608cbfc0d1c90ac3150ae6329da461b095b2c90a1e6828e21f20f34 |
| Route | afcfa103684c4577aa6eb87632d01b710ff877d00111d35d240e238c375e6a6a |
| Steering | 317fe06ea7c13c4db017c25de15bc8fe0c35c7969e953146c9c5e198c956ae29 |
| Vectors | 514e68406358bb110c624774763a162ee5cb38c8819b9476d7da9e7a859df90c |
| Axles | dcb29978ee51aeeeca80e9c86064cef306c70f6e8315863954a5c53b5ecac2dc |
| Clock | 5730853ffc31a0b3ef5157c9724bd0ab8d1f0e745583cc3f8a48d788a10f6c5a |
| Mixed player | fe78d508bae3f7ca00bb44c4411a3d1406f4f286d70a85c546c1989d8583e274 |

Local evidence lives under build/carnage23/parity/delivery-244h3_9i
with the link audit and mixed controls in its parent directory. This is a
fixed-clock lifecycle check. No frame-rate or human qualification is implied.
