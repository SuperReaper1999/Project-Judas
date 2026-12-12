# Native delivery

A Linux export proof using the delivery function from Carnage
with the fixed instance changes in game commit 716a31b. A parcel launches six metres off-centre.
Its fixed controller steers toward the centreline, passes the orange checkpoint and stops at the green dock under physics.
The script owns elapsed seconds, checkpoint and completion flags, and a
reserved fourth double. No input or collision callback drives the timer.
This deliberately small scene has one script asset and one slot.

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

Engine base 41b02446, 1280×720 Vulkan, X11, GTX 970 driver 580.196.07.
The launcher used the same PlayVulkan.sh as Carnage with the delivery
package installed beside it. All three processes reported zero JSON
contexts. The gate latched at tick 62.
The save retained tick 86, elapsed 1.433333408087492 and the checkpoint
flag. Reload restored the parcel at z = −25.199890. At tick 232 the
parcel had stopped at z = −54 and the completion flag latched with the
timer frozen at 3.8666668683290482. Scene reload cleared progress.

The first tick set lateral speed to −0.9. At save the parcel was still
steering with x = 0.439157 and lateral speed −1.039599. The dock
completion offset was 0.001230. All 603 harness rows and five PNGs
matched a QuickJS replay of the same functions in a mixed player.
The test appends an ordinary class adapter in a temporary project copy.
The comparison covers visible motion and reported physics. The native
state trace is checked separately against its uninterrupted control.

To repeat after the native audit, use a matching mixed player and
exporter in `MIXED_BUILD`, the printed native evidence directory in
`RUN`, a Carnage `PlayVulkan.sh` launcher and an existing scratch directory.

```sh
python3 tools/workspace_storage.py run -- python3 "$P/Tests/compare_mixed.py" "$MIXED_BUILD" "$RUN" "$LAUNCHER" "$SCRATCH"
```

The Release player is 67,836,576 bytes. Its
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

The guarded mixed player exited 86 on a genuine QuickJS creation attempt.
Without the guard override, mixed Carnage passed both
450-frame launcher runs against the reference telemetry, 29 events and
seven screenshots, with its fixed instance enabled and disabled.

| SHA-256 | Identity |
|---|---|
| Native player | 92ca46c46d435e3ea7b30fb09ab5b703a322d2e6d5d286e25e34f6afd0df90fc |
| Script | cad95ff57a08392ffc77cc07f4eb70c39c8deab42bd8e4bddef51257c3ed512f |
| Scene | ee1fe7627101e0fd910f1a79c9cfdcd26887d87887d3c22098d31c6c75174419 |
| Mixed player | fbdcd11d74dc7752ca8bd96f4b72eeae765006f67ff56b6e5dc06168fd67ed94 |

Local evidence lives under build/carnage23/steer/delivery-3tlo3pdo
with the link audit and mixed controls in its parent directory. This is a
fixed-clock lifecycle check. No frame-rate or human qualification is implied.
