# Native delivery

A Linux export proof using the delivery function from Carnage
with the fixed instance changes in game commit 716a31b. A parcel launched by the compiled start callback
passes the orange checkpoint and stops at the green dock under physics.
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

Engine base fa02e136, 1280×720 Vulkan, X11, GTX 970 driver 580.196.07.
The launcher used the same PlayVulkan.sh as Carnage with the delivery
package installed beside it. All three processes reported zero JSON
contexts. The gate latched at tick 62.
The save retained tick 86, elapsed 1.433333408087492 and the checkpoint
flag. Reload restored the parcel at z = −25.199890. At tick 232 the
parcel had stopped at z = −54 and the completion flag latched with the
timer frozen at 3.8666668683290482. Scene reload cleared progress.

Against fa02e136, all five screenshots, every script state and every
physics row except reset frame 199 matched. That frame now exposes the
scene velocity of zero before the new instance sets z velocity to −12.
The proof checks the write on cold launch and reset, plus one callback
per fresh instance and none on the restored instance.

The Release player is 67,832,344 bytes. Its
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
| Native player | 902d51194aeb36dc3c1cc5d00f46bda1a549b8676107764c9a5e7be56a361c2c |
| Script | 290d5d49f3c3ed77828a8249ba1bf2ffb1321e4d8a7d2cd98f064ea0cee964ca |
| Scene | cb65ab3bf62a79437d8a8ae62ee98754c2e18301a2b3f936bda621cab03d3d78 |
| Mixed player | bfe536d001d5ca531bf7006d8cee4b84fd0ab1e1884a502d4ce6886d40c4a14a |

Local evidence lives under build/carnage23/binding/delivery-fn2wte1_
with the link audit and mixed controls in its parent directory. This is a
fixed-clock lifecycle check. No frame-rate or human qualification is implied.
