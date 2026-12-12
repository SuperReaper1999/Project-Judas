# Native delivery

A Linux export proof using an ordinary class based on Carnage's delivery
controller (game commit 716a31b). A parcel launches six metres off-centre.
Its fixed controller steers toward the centreline, passes the orange checkpoint and stops at the green dock under physics.
The scene has two slots and four registered scripts. Delivery steers
the parcel. Guide steers a blue beacon toward the checkpoint at x = −2.5,
z = −21. Both import the same function from `steering.js`, with Guide
using a local alias. Guide searches the read-only stops and profiles
in `route.js` with `find` and `findIndex` for its target and steering gains. Neither class has a compiler marker.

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

Engine base 4e845122, 1280×720 Vulkan, X11, GTX 970 driver 580.196.07.
The launcher used the same PlayVulkan.sh as Carnage with the delivery
package installed beside it. All three processes reported zero JSON
contexts. The gate latched at tick 62.
The save retained steering tick 86, offset 0.45648366212844849, elapsed 1.433333408087492 and the checkpoint
flag. Reload restored the parcel at z = −25.199890. At tick 232 the
parcel had stopped at z = −54 and the completion flag latched with the
timer frozen at 3.8666668683290482. Scene reload cleared progress.

The first tick set lateral speed to −0.9. At save the parcel was still
steering with x = 0.439157 and lateral speed −1.039599. The dock
completion offset was 0.001230. All 603 harness rows and five PNGs
matched a QuickJS replay of both classes in a mixed player.
Both exports used identical source bytes without an adapter.
The comparison covers visible motion and reported physics. The native
state trace is checked separately against its uninterrupted control.

To repeat after the native audit, use a matching mixed player and
exporter in `MIXED_BUILD`, the printed native evidence directory in
`RUN`, a Carnage `PlayVulkan.sh` launcher and an existing scratch directory.

```sh
python3 tools/workspace_storage.py run -- python3 "$P/Tests/compare_mixed.py" "$MIXED_BUILD" "$RUN" "$LAUNCHER" "$SCRATCH"
```

The Release player is 67,860,096 bytes. Its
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
the guide was within 0.009 m of its target. Changing the shared helper
or rebinding the guide slot to the parcel class with incompatible
properties each stopped the player at startup with exit 1.

The guarded mixed player exited 86 on a genuine QuickJS creation attempt.
Without the guard override, mixed Carnage passed both
450-frame launcher runs against the reference telemetry, 29 events and
seven screenshots, with its fixed instance enabled and disabled.

| Identity | SHA-256 |
|---|---|
| Native player | 87adc3272f005c396efdafaed3de0b44f18d6b9e4ef165f425e7f545b00e5bfd |
| Delivery | f76422854a2f7800eb568c970e2770b09af36b4cda5a77f1a8f12b9c6c58e08c |
| Scene | 1fa862111b198df4a164d84e1e7e13a4462a7bafdd55df88e694c93bb85e3289 |
| Guide | d566ff1f4baa820934d7c3d9ffa120013d2088f4cf556207f297c5d44be99163 |
| Route | 4f43d1734c4b57b169a9dade78f9c27923a5dc30eebc966442324a239495a968 |
| Steering | 317fe06ea7c13c4db017c25de15bc8fe0c35c7969e953146c9c5e198c956ae29 |
| Mixed player | dbeadf16a4209d0dd40a6c5852d26b9ad6f7926c65a9efabc2a2921430d81a95 |

Local evidence lives under build/carnage23/data/delivery-r7xfqx8b
with the link audit and mixed controls in its parent directory. This is a
fixed-clock lifecycle check. No frame-rate or human qualification is implied.
