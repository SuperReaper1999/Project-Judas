# Native delivery

A Linux export proof using the delivery function from Carnage
with the fixed instance changes in game commit 716a31b. A moving parcel
passes the orange checkpoint and stops at the green dock under physics.
The script owns elapsed seconds, checkpoint and completion flags, and a
reserved fourth double. No input or collision callback drives the timer.
This deliberately small scene has one script asset and one slot.

## Reproduce

From the repository root, use an existing configured Linux Release build with GNU ld
with the project's normal dependencies. Choose a fresh export directory.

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

Engine base f536ad73, 1280×720 Vulkan, X11, GTX 970 driver 580.196.07.
The launcher used the same PlayVulkan.sh as Carnage with the delivery
package installed beside it. All three processes reported zero JSON
contexts. The gate latched at tick 62.
The save retained tick 86, elapsed 1.433333408087492 and the checkpoint
flag. Reload restored the parcel at z = −25.199890. At tick 232 the
parcel had stopped at z = −54 and the completion flag latched with the
timer frozen at 3.8666668683290482. Scene reload cleared progress.

The Release player shrank from 70,879,736 to 67,827,720 bytes. Its
`judas-native.map` includes these adjacent inputs (excerpt).

```text
LOAD CMakeFiles/judas.dir/JudasNativeScript.cpp.o
LOAD libjudas_native_engine.a
LOAD libjudas_profiler.a
LOAD libjudas_graphics_caps.a
LOAD libjudas_vulkan.a
```

The audit found StandaloneScripts.cpp.o and no QuickJS inputs or VM
symbols. The mixed link includes libjudas_quickjs.a and the same audit
rejects its JS_Eval symbol. The host exporter still uses QuickJS.

The guarded mixed player exited 86 on a genuine QuickJS creation attempt.
The native export exited 1 for changed source and for disabled native
execution. Without the guard override, mixed Carnage passed both
450-frame launcher runs against the reference telemetry, 29 events and
seven screenshots, with its fixed instance enabled and disabled.

| SHA-256 | Identity |
|---|---|
| Native player | 8f73472c1defc2d1b5f5e630d6ed3f57af880b2e6eb4cab4b4e7ad689edbd176 |
| Script | e9a66d7a91f82461cf11586ef4ff53ee86fbca15ae4a187ef2e47928f834f80d |
| Scene | b738e2128af4202990ef04598116b66beb2f0e384bdff8e6669af9c83cb761ff |
| Mixed player | 0f4f0ee29a522089c12b6dd8e75441b2f9629429e51434131227b288d14176d7 |

Local evidence lives under build/carnage23/linkfree/delivery-9uqg67xl
with negative and mixed controls in its parent directory. This is a
fixed-clock lifecycle check. No frame-rate or human qualification is implied.
