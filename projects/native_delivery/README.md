# Native delivery

A Linux export proof using an ordinary class based on Carnage's delivery
controller (game commit 716a31b). A parcel launches six metres off-centre.
Its fixed controller steers toward the centreline, passes the orange checkpoint and stops at the green dock under physics.
The scene contains one slot and two registered scripts. The class calls
the pure steering helper from `steering.js`. The slot overrides stiffness
from 4 to 9 and uses the damping default of 6. The class persists elapsed
time and two flags alongside a nested steering offset and tick count.

## Reproduce

From the repository root, use an existing configured Linux Release build with GNU ld
and the project's normal dependencies. Choose a fresh export directory.

```sh
B=build/native-delivery
P=projects/native_delivery
python3 tools/workspace_storage.py run -- cmake -S . -B "$B" -DCMAKE_BUILD_TYPE=Release -DJUDAS_NATIVE_JS="$PWD/$P/Assets/delivery.js"
python3 tools/workspace_storage.py run -- cmake --build "$B" -j2 --target judas judas_export
python3 tools/workspace_storage.py run -- "$B/judas_export" "$P/Delivery.judasproj" "$B/package" "$B/judas"
python3 tools/workspace_storage.py run -- python3 "$P/Tests/audit_link.py" "$B" "$B/package/judas"
python3 tools/workspace_storage.py run -- python3 "$P/Tests/prove.py" "$B/package/judas" "$B/evidence"
```

The test also accepts a shell launcher that runs this package. It creates
fresh XDG storage and compares a save process and a separate load process
with an uninterrupted third launch. The reset uses the scene service.
The trace records the restored row and tick count. The test checks all
285 state samples, the parcel position and velocity up to the reload
boundary and the 32 post-reset samples. Screenshots and logs stay in
the printed evidence directory. Clear JUDAS_NATIVE_JS in the build cache
before building an ordinary player in the same tree.

## Recorded Linux run

Engine base 76a97f4c, 1280×720 Vulkan, X11, GTX 970 driver 580.196.07.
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
matched a QuickJS replay of the same class in a mixed player.
Both exports used identical source bytes without an adapter.
The comparison covers visible motion and reported physics. The native
state trace is checked separately against its uninterrupted control.

To repeat after the native audit, use a matching mixed player and
exporter in `MIXED_BUILD`, the printed native evidence directory in
`RUN`, a Carnage `PlayVulkan.sh` launcher and an existing scratch directory.

```sh
python3 tools/workspace_storage.py run -- python3 "$P/Tests/compare_mixed.py" "$MIXED_BUILD" "$RUN" "$LAUNCHER" "$SCRATCH"
```

The Release player is 67,850,088 bytes. Its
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

Touching only the helper regenerated the C++ translation unit. Changing
its packaged bytes and supplying an unknown property in separate copies
both stopped startup with exit 1. The initial replay assertion treated
the whole row as frozen after delivery. The test now checks the frozen
timer and flags separately from the continuing per-tick offset and count.

The guarded mixed player exited 86 on a genuine QuickJS creation attempt.
Without the guard override, mixed Carnage passed both
450-frame launcher runs against the reference telemetry, 29 events and
seven screenshots, with its fixed instance enabled and disabled.

| SHA-256 | Identity |
|---|---|
| Native player | 3cf5f966e18c003d840dad66cc6c933d247f0055ce765b8d96a00d7459a9640c |
| Script | a704868bd0903eda6227ad67b05b88e2803fa1ebc3cf6ec9b700c623bb824c74 |
| Helper | 317fe06ea7c13c4db017c25de15bc8fe0c35c7969e953146c9c5e198c956ae29 |
| Scene | e57d02ed68f5437e7c689352b3081b60b1b6e1604347329f91083dbfe9292852 |
| Mixed player | dd4c6462b60873fc3c1142a47d7c177acd9ec25f5a1d543e46cfa14063cebbfe |

Local evidence lives under build/carnage23/modules/delivery-55kup25b
with the link audit and mixed controls in its parent directory. This is a
fixed-clock lifecycle check. No frame-rate or human qualification is implied.
