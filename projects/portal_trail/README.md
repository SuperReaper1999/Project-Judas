# Rift Patrol

Close three portals on one offline World Map Pipeline tile. Play the entire
game by touch or mouse. Android can also use a foreground GPS fix. Both inputs
use the same map, objective IDs, completion rules and progress slot.

## Play

1. Tap a numbered ring to send the drone there. Tap **Seal portal** when it
   arrives. A green check marks the site. Each closure saves automatically.
2. **Use GPS** is optional. Only this button asks Android for location. The
   game accepts a precise grant, listens while in the foreground and requires
   two distinct, recent, consistent readings at the site. The player must
   still tap **Seal portal**. Tap another ring to fly by touch at any time.
3. Wait for **Saved** before leaving. A cold launch restores the checks in
   touch mode. After all three, **New patrol** asks for a second tap before
   replacing progress.

The blue dot is the touch drone. The pink **YOU** marker shows your phone,
including over an open or sealed ring. The heading identifies GPS or an
Android estimate and shows the reported accuracy. Large uncertainty appears
as a shaded circle. Only satellite fixes count toward GPS sealing. A network
or fused estimate can show your position while waiting, even if Android
reports a very small error. The map and objectives still work offline.

If there is no position, check the elapsed time and satellite status at the
bottom. After ten seconds the game suggests trying open sky or tapping a ring.
Some phones do not report satellite counts. A missing count is distinct from
zero satellites. No marker appears for an expired or off-map centre. Tap
**Use touch** or any open ring to end the foreground session.

You can test the permission change from anywhere. Close the first portal by
touch, grant Precise from **Use GPS**, then tap **Save**. In Android's app
settings switch **Use precise location** off and reopen the game. Look for
**1 / 3**, the green check and **Approximate location**. Finish by touch.
There is no need to visit any site. See [map sources and limitations](MAP_SOURCES.md).

## Build locally

Use an Experimental Release build with the desktop exporter, editor, player,
script checker and scene author. The authoring host needs Python 3.11+, NumPy
and pycairo. Set `native` to that build directory and `wmp` to the existing
survey root containing `inputs` and `final_outputs`. Run from the repo root.

```sh
game=.cache/rift-patrol/game
python3 tools/workspace_storage.py run -- python3 -B projects/portal_trail/author.py \
  --wmp "$wmp" --scene-author "$native/judas_scene_author" --out "$game"
"$native/judas_editor" "$game/Rift_Patrol.judasproj"
```

Use an unused output directory. The generator verifies the registered
`tile_0_0` bounds, projects the supplied roads, paths, buildings, terrain and
vegetation, and snaps the objectives to mapped paths. The generated
`survey.json` records input hashes, map hash, scale and site positions. The
runtime needs only the game assets. The survey and generated assets stay local.

See [Android setup](../../docs/ANDROID.md) for the SDK and development signing.
Add `--touch-only` to the **author** command for a project declaring no
permissions. The normal project declares coarse and fine foreground location.
Neither variant requests Internet or background location.

```sh
python3 tools/workspace_storage.py run -- python3 tools/build_android.py \
  "$game/Rift_Patrol.judasproj" --id org.projectjudas.riftpatrol --name "Rift Patrol" \
  --orientation portrait --abis arm64-v8a,x86_64 --channel Experimental \
  --exporter "$native/judas_export" --desktop-runtime "$native/judas" \
  --output .cache/rift-patrol/RiftPatrol.apk
```

## Rules and checks

- [survey.js](survey.js) rejects invalid, future, stale, inaccurate, off-map
  and implausibly jumping readings. Each observed fix must be at most three
  seconds old and report positive accuracy of at most 12 m. Its uncertainty
  circle must fit inside the 35 m site radius. Confirmation requires a second
  sample 250–3000 ms later. Repeating a poll cannot confirm a site. Accuracy is
  an estimate. This exercise cannot verify a person's physical presence.
- [patrol.js](patrol.js) rechecks permission and position on the action itself.
  Pausing stops GPS. The [progress profile](../../docs/judasjs/saves.md)
  stores only sealed IDs, never device fixes or permission decisions.
- [prove_desktop.py](prove_desktop.py) uses separate user data, the normal
  standalone exporter and toolbar Play/Stop. It checks a portrait save,
  landscape continuation and final cold load, plus editor slot isolation.
- [prove_android.py](prove_android.py) starts its own disposable, read-only
  **English API 36** AVD with host graphics. Use an AVD without the game
  installed and a development APK with its matching receipt and survey.
  Install Python Pillow for the screenshot checks. The test checks the
  rendered pink marker, parked blue drone and completed portal check mark.
  This test uses system dialogs, simulated GNSS, controlled GPS, network and
  fused providers, and the Android Settings precision switch. It checks a
  silent satellite feed, display-only estimates, poor and stale fixes,
  the phone marker at a portal and the explicit GPS closure.
  It checks process death, unchanged slot bytes, resumed play and revocation.
  It never installs on a connected phone.

```sh
node projects/portal_trail/survey.test.mjs
python3 tools/workspace_storage.py run -- python3 -B projects/portal_trail/prove_desktop.py \
  --build "$native" --game "$game" --out .cache/rift-patrol/desktop
python3 tools/workspace_storage.py run -- python3 -B projects/portal_trail/prove_android.py \
  --avd "$avd" --game "$game" --apk .cache/rift-patrol/RiftPatrol.apk \
  --abi x86_64 --out .cache/rift-patrol/android
```

Each proof needs a fresh output directory. Use a Linux display that can fit a
720 × 1400 window for the desktop test. Pass `--upgrade-from path/to/old.apk`
with a matching build receipt to verify an in-place update from an older
GPS-enabled preview. The test earns a portal, grants Precise, installs the
new APK over the old one and checks the saved bytes and continued play.
To check the permission-free build too,
pass `--control` with a second development APK built from the same survey with
`--touch-only`, package ID `org.projectjudas.testtouch23`, portrait orientation
and x86_64 support. The replay attempts to use GPS and closes a portal by touch
before installing the GPS-enabled game.

The additional
[Moon Laundrette replay](../native_delivery/Tests/prove_moon_progress.py)
takes `--build`, `--control` (the frozen 2.1 inventory) and `--out`. It writes a
separate editable project, earns rewards in a running shift, changes the
scene, re-exports and checks that the second hand wash actually clears static
on the fresh first ticket. It verifies the original inventory before and after.
