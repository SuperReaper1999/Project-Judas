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

Engine base 086bea57, 1280×720 Vulkan, X11, GTX 970 driver 580.196.07.
The launcher used the same PlayVulkan.sh as Carnage with the delivery
package installed beside it. All four processes reported zero JSON
contexts. The gate latched at tick 62.
The save retained steering tick 86, offset 0.45648366212844849, elapsed 1.433333408087492 and the checkpoint
flag. Reload restored the parcel at z = −25.199890. At tick 232 the
parcel had stopped at z = −54 and the completion flag latched with the
timer frozen at 3.8666668683290482. Scene reload cleared progress.

The first tick set lateral speed to −0.9. At save the parcel was still
steering with x = 0.439157 and lateral speed −1.039599. The dock
completion offset was 0.001230. All 888 harness rows and five PNGs
matched a QuickJS replay of both classes in a mixed player.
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

The Release player is 67,865,056 bytes. Its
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
| Native player | 9e9b632387fa4037cd888b5d845f9753e47410499cbecf3a902f1d84feb5f557 |
| Delivery | c5654a0f56ee435c964cebcd6d0327a0834b09addbf27381ac9f3d79f24708c7 |
| Scene | 1fa862111b198df4a164d84e1e7e13a4462a7bafdd55df88e694c93bb85e3289 |
| Guide | 93aeb17e4d2dbe922709da34d9c0201e49e66e89f647a2d88e0e8565514aafc6 |
| Route | b75b851a7ac77b32c89e20dc9a2a2361677548cab34de1c742003546d9ca9fc9 |
| Steering | 317fe06ea7c13c4db017c25de15bc8fe0c35c7969e953146c9c5e198c956ae29 |
| Mixed player | 970881cf9a8717d46d667c9542b61cc02dba719d7519efe01215de575c5b1235 |

Local evidence lives under build/carnage23/service/delivery-zq7_jsj7
with the link audit and mixed controls in its parent directory. This is a
fixed-clock lifecycle check. No frame-rate or human qualification is implied.
