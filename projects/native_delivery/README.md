# Native delivery

A Linux export proof using the delivery function from Carnage
with the fixed instance changes in game commit 716a31b. A moving parcel
passes the orange checkpoint and stops at the green dock under physics.
The script owns elapsed seconds, checkpoint and completion flags, and a
reserved fourth double. No input or collision callback drives the timer.
This deliberately small scene has one script asset and one slot.

## Reproduce

From the repository root, use an existing configured Linux Release build
with the project's normal dependencies. Choose a fresh export directory.

```sh
B=build/native-delivery
P=projects/native_delivery
python3 tools/workspace_storage.py run -- cmake -S . -B "$B" -DCMAKE_BUILD_TYPE=Release -DJUDAS_NATIVE_JS="$PWD/$P/Assets/delivery.js"
python3 tools/workspace_storage.py run -- cmake --build "$B" -j2 --target judas judas_export
python3 tools/workspace_storage.py run -- "$B/judas_export" "$P/Delivery.judasproj" "$B/package" "$B/judas"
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

Engine base 082de129, 1280×720 Vulkan, X11, GTX 970 driver 580.196.07.
The launcher used the same PlayVulkan.sh as Carnage with the delivery
package installed beside it. All three processes reported zero JSON
contexts with the runtime guard armed. The gate latched at tick 62.
The save retained tick 86, elapsed 1.433333408087492 and the checkpoint
flag. Reload restored the parcel at z = −25.199890. At tick 232 the
parcel had stopped at z = −54 and the completion flag latched with the
timer frozen at 3.8666668683290482. Scene reload cleared progress.

The guarded mixed player exited 86 on a genuine QuickJS creation attempt.
The native export exited 1 for changed source and for disabled native
execution. Without the guard override, mixed Carnage passed both
450-frame launcher runs against the reference telemetry, 29 events and
seven screenshots, with its fixed instance enabled and disabled.

| SHA-256 | Identity |
|---|---|
| Native player | a3eab118b62fe089a287aba291eb7dfbb6a31d9c626412cf40eca72955ef7891 |
| Script | e9a66d7a91f82461cf11586ef4ff53ee86fbca15ae4a187ef2e47928f834f80d |
| Scene | b738e2128af4202990ef04598116b66beb2f0e384bdff8e6669af9c83cb761ff |
| Mixed player | bd3447d20b5de7e784956e80cac2b7a464c687fc56cdd4b06bd50fed4bc5c369 |

Local evidence lives under build/carnage23/delivery/delivery-vuh8ltpq
with negative and mixed controls in its parent directory. This is a
fixed-clock lifecycle check. No frame-rate or human qualification is implied.
