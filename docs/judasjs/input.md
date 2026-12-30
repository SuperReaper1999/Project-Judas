# Read actions and handle device requests

Bind an action and test press, hold and release with the game focused. Use player-scoped input for local players. Android document and device callbacks need a matching Android host. Handle cancellation separately from a successful result with no data.

## input

`import {input} from 'judas'`. Names refer to the current project's input map.
`held(name)`, `pressed(name)`, `released(name)` return booleans; `axis(name)`
returns a number. Unknown names/no attached input return false/zero. `vector(name)`
returns a copied `{x,y}` for a named paired binding, or neutral for an unknown name.
Paired controller reads are described below; there is still no raw key/mouse polling or
input-consumption API exposed to JS. Project/editor/C++ own logical-map authoring;
scripts may rebind existing controls through the rebinding methods below.

Frame action edges live for one logical frame. Fixed callbacks use a latched
snapshot: a short press across zero-step frames survives to the next fixed step,
then does not repeat in later catch-up steps. Read an edge in one behavioural
phase; reading it in update AND fixedUpdate can intentionally observe it twice.
The engine does not consume it just because one script read it.

Axes retain source semantics: keyboard/stick axes generally normalize/clamp to
[-1,1], sticks use configured deadzones; mouse/wheel axes are relative frame
deltas. Fixed callbacks read the current axis snapshot, not redistributed mouse
motion. Apply mouse look once in `update`/`uiUpdate`, using stick rate × dt where
appropriate. UI can consume a logical action and all actions/axes sharing its
physical bindings; consumed reads are false/zero for that frame's fixed steps.
One active logical gamepad is supported; hardware feel remains operator-tested.

## Runtime rebinding

`input.getBindings()` returns a detached array using the same `PlayerInputEntry`
records as local-player maps. `input.setBindings(map)` requests new physical
bindings for those **same logical names and types**; `null` restores the map
configured by the project/host. Invalid bindings, added/removed controls and type
changes throw. The request publishes at the next `InputSystem::BeginFrame`,
neutralizing old input rather than replaying a held button into a new action.
Callbacks keep their current input snapshot until that boundary. A rejected
request preserves the active and previously queued maps.

These methods configure the ordinary main input source. Device-scoped local
players use `LocalPlayer.setInputMap`; externally supplied logical/network input
must be rebound at its owning source. With no active input snapshot, the getter
returns an empty array and the setter returns false; retry from `uiUpdate` when
restoring saved project state. The API does not modify `.judasproj` files or
silently write player preferences to disk. Persistence policy belongs to the game.

The optional [pause-menu example](examples/pause-menu.js) uses these methods and
keeps chosen bindings in its JSON state for normal game saves. Its Settings list
uses the actual project controls. A searchable physical-control list and explicit
Apply make the example usable without raw key polling. UI navigation bindings
are read-only in this example so users retain a way back to the controls menu.

[Index](../JUDASJS.md) · [Lifecycle](lifecycle.md) · [Character](character.md)

## Device tilt (Android)

Call `input.setTiltEnabled(true)` from a game input callback to opt in.
Read `input.tilt` for the latest copied accelerometer sample, or `null`
while waiting for the first sample, on a device without an accelerometer,
on desktop/browser, or with tilt disabled. The axes follow the active screen
rotation. Positive X points right, positive Y points up and positive Z points
out of the screen. Values are in m/s² and include gravity and device motion.
They are raw readings, so calibrate the neutral position or smooth them in
the project if needed.

```js
import {input} from 'judas';
// When the player enables or disables tilt controls in Settings:
input.setTiltEnabled(tiltControlsEnabled);
// In fixedUpdate, fall back to a mapped movement axis while tilt is unavailable.
const tilt = input.tilt;
const horizontal = tilt ? Math.max(-1, Math.min(1, tilt.x / 4)) : input.axis('move_x');
```

The gameplay accelerometer opens only while opted in and the app is active
and focused. On focus loss or backgrounding its snapshot is discarded, and
fresh samples resume when the app regains focus. This is a device-wide
main-input snapshot. Projects own any player assignment and user preference
persistence. SDL's own Android orientation monitoring follows its existing
lifecycle independently of the gameplay opt-in.

## Paired sticks

| Method | Result |
|---|---|
| `stick(side)` | Side `left` or `right`; copied current raw `{x,y}` with components in [-1,1]. |
| `stickDelta(side)` | Side `left` or `right`; copied net raw change during the latest render input pump, components in [-2,2]. |
| `vector(name)` | Copied processed named paired binding `{x,y}`. |
| `stickSamples(side, afterSequence=0)` | Non-destructive ordered observation snapshot; cursor must be a nonnegative safe integer. |

Both raw components belong to the **same selected controller**. Values use the
existing signed SDL normalization (negative /32768, positive /32767), X right is
positive, Y down is positive. Raw means before Judas deadzone, scale, smoothing
or response processing; controller firmware and OS processing still apply.
Raw diagonals are not clamped to a unit circle. Existing scalar axis mappings,
buttons, triggers and mouse/keyboard bindings keep their previous processing.
Invalid side names/cursors throw TypeError, including a cursor ahead of this
input service (for example one retained from another service lifetime). No
controller/unavailable or UI-consumed gameplay input yields neutral values.
These are input snapshots, not mutable device state.
When a callback has no attached input service, pair reads are neutral and
`stickSamples(side,0)` returns empty history with sequence 0, both flags false
and capacity 128. A positive retained cursor then fails the same ahead-cursor
check; keep cursors within their input-service/world lifecycle.

The current raw pair and frame delta advance on the ordinary render-frame input
pump, even if no fixed step runs. Repeated readers see the same snapshot. Delta is
an **endpoint difference**, not path length: neutral → diagonal → neutral can have
zero delta. Use history to retain delivered intermediate movement.

### Circular vector binding

Add a vector entry in the project's existing input map/inspector. Example named-authoring
named `input` document (the same `data` is the project's named `input` group):

```json
{
  "schema": 1,
  "kind": "input",
  "data": [{
      "name": "flick_stick", "axis": false, "vector": true,
      "bindings": [{
        "control": "stick:Right", "scale": 1, "scaleY": 1,
        "deadzone": 0.2, "circular": true
      }]
    }]
}
```

`stick:Left`/`stick:Right` select the whole physical pair. `scale` acts on X,
`scaleY` on Y; negative scales invert. Both must be finite. With `circular:true`,
let raw pair `v`, magnitude `m`, inner deadzone `0 <= d < 1`:

```text
m <= d: (0,0)
m > d:  (v/m) * min(1, (m-d)/(1-d))
```

This radial response is applied **once**, then the two signed scales, then
component clamping to [-1,1]. It preserves the raw direction before deliberate
unequal scaling/inversion. Raw `stick()` is unaffected. `circular:false` retains
independent component deadzone processing; omitted fields mean `vector:false`,
`scaleY:1`, `circular:false`. Existing maps need no changes. Invalid/nonfinite
settings are rejected by ordinary input-map validation. Multiple bindings retain
normal summed/component-clamped map behaviour.

Legacy maps without new fields continue writing version 1. The new legacy format
uses version 2 and kind 2 for vectors:

```text
2 1 "flick_stick" 2 1 "stick:Right" 1 0.2 1 1
```

Each binding stores `control scale deadzone scaleY circular`; existing action/axis
kinds remain 0/1. Named load/save and the input inspector use the same InputMap.

### Ordered observations and fixed-step delivery

`stickSamples()` returns:

```js
{samples: [{sequence, time, x, y}], sequence, reset, overflow, capacity: 128}
```

`sequence` is the latest **global** monotonic observation/reset cursor, shared by
both sticks and retained across resets; each returned sample's sequence is strictly
ordered. `time` is monotonic **seconds since this InputSystem was constructed**,
measured at receipt by the backend pump; it is neither simulation elapsed time
nor a precise hardware capture timestamp. Capacity is 128 observations **per
stick**. Only delivered movement can be retained; this does not recover movement
that the device/backend never reported.

Store the returned cursor per recognizer. Read after that cursor to process each
new observation once in `fixedUpdate`; zero-step frames accumulate observations,
and further catch-up steps return none until the next delivered change. Readers
do not steal samples from other scripts. A frame reader may separately inspect
the latest raw/circular pair and delta for presentation.

`reset:true` means the cursor predates a focus/controller/session/pause history
reset; clear previous recognizer state before processing the **included new**
samples. `overflow:true` means older requested observations were evicted; the
returned suffix is incomplete, so do not classify it as a complete flick. Adopt
the returned cursor and restart recognition from a known baseline. The first
observation after reset/reassignment/focus regain establishes a baseline without
creating movement/delta, avoiding artificial flicks. Disconnect, focus loss,
pause and scene lifecycle clear pending history rather than replaying stale
actions on resume. An observation history does not move authoritative gameplay
into render callbacks.

[Copyable right-stick reader](examples/paired-stick.js) shows both values, frame
delta, independent cursor/reset/overflow handling and recent ordered samples.
[100-ray fan](examples/ray-fan.js) demonstrates the corresponding query batch.
[The small operator fixture](cookbook.md) displays these
samples using ordinary authored UI, with C for same-world scalar comparison.

## time

`time.elapsed`: authoritative simulation seconds (fixed clock, pauses with world).
`time.delta`: current callback's delta, seconds. `time.fixed`: current phase flag.
Neither is wall clock or an interpolation timestamp. Teardown retains the last
callback timing; do not integrate motion in `destroy`. Frame catch-up is bounded;
this is not a guaranteed replay/network determinism protocol.

## console

`console.log(...values)` converts each with JS String, joins with spaces and
writes `JS: ...` to application stdout. It returns undefined. Objects generally
print `[object Object]`; use `JSON.stringify` for structured output. No warn/error,
log levels, file sink or developer debugger API. The virtual module also sets
`globalThis.console` to this object.

## input.pointerCapture

Boolean get/set request for relative pointer capture in this runtime world.
Modal UI temporarily releases actual capture; the getter reports script intent,
not device state. The request resets at world destruction/authored reset.
New projects start uncaptured until a script requests capture. There is no native gameplay capture adapter.

## Touch and pointer snapshots

`input.touches` is a copied array of up to ten currently active contacts. Each
`{id,x,y,pressure}` uses normalized [0,1] top-left **window** coordinates. IDs are
process-local monotonic safe integers, distinct across device/finger pairs and
not durable save references. Track an ID while held; disappearance means release
or cancellation. Pressure is clamped [0,1], and may be synthetic on devices with
no pressure sensor. Invalid/nonfinite backend input is ignored. Snapshots do not
consume contacts and are available in frame/fixed callbacks. Multiple fixed
steps can observe the same contact. No historical touch-edge queue is implied.

`input.pointer` is a copied `{x,y,down}` normalized primary mouse/pointer snapshot.
Desktop projects can implement the same drag policy without raw keyboard/mouse
polling. A complete press/release between callbacks leaves `down: false`.
For mouse taps, add a project action bound to `mouse:Left` and retain its
`pressed`/`released` edges alongside the held snapshot. This also preserves a
short click across render frames with no fixed step. Do not infer all button
edges solely from changes in `pointer.down`; it is not an event queue. Android's primary touch also drives ordinary UI clicks through SDL;
additional fingers remain independently visible through `touches`. Coordinate
mapping is project policy: use `world.project`/`world.viewport` for a physical board
or camera. Modal menus must gate a game's touch behaviour just as other input.
Focus loss, OS backgrounding and input reset clear held contacts. Handle rotation
by reading current coordinates/viewport rather than caching pixel dimensions.

## Local players

Use [players and PlayerInput](local-multiplayer.md) for independent routes. The
global input namespace deliberately retains its existing aggregate/selected-pad
behaviour. SDL touch-generated mouse events remain on the global UI route and
are excluded from another player's physical-mouse assignment.

### Gamepad and Android vibration

Use a short pulse for feedback, and make it optional in your game settings.

```js
import {input} from 'judas';

if (settings.vibration) input.rumble({low: 0.6, high: 0.3, seconds: 0.15});
else input.stopRumble();
```

- `input.canRumble` reports whether the selected gamepad and Android handset can vibrate. It returns a fresh `{gamepad, phone}` value.
- `input.rumble(options)` returns true when a device accepts the pulse. The default `device: 'auto'` tries the selected gamepad first, then the Android handset. Choose `'gamepad'` or `'phone'` to target one type. For local multiplayer pass `device: 'gamepad', gamepad: deviceId` with a connected token from the local device API. An unavailable device or an all-zero pulse returns false.
- Both strengths default to zero and must be in 0–1. Duration is in seconds, greater than zero and at most five. Invalid options throw. Each pulse replaces the pulse on its target. The handset uses the greater of the two strengths and falls back to its standard amplitude when hardware cannot vary it.
- `input.stopRumble()` cancels local pulses. Pause, loss of focus, Android backgrounding and world replacement also cancel pulses. The output is local to the running device. Browser runtimes and builds using SDL older than 2.0.18 report gamepad vibration unavailable.

For headless tests use `HAPTICS both 0` in a [runtime harness script](../TEST_HARNESS.md). This simulates the two targets and records output without activating hardware.

## Local game reminders

Declare `notifications` in [Android permissions](../ANDROID.md#per-game-permissions).
Offer a player-controlled switch. Call the following from its button handler.
If the Android permission dialog opens, wait for the game to resume and the
player to press Enable again. Never request access from an update loop.

```js
import {permissions, notifications} from 'judas';

function enableReminders() {
  const access = permissions.status('notifications');
  if (access.state !== 'granted') return permissions.request('notifications');
  return notifications.enable();
}

function checkpointSaved() {
  return notifications.show(1, 'Checkpoint saved', 'You can resume at the camp.');
}

function clearCheckpoint() { return notifications.cancel(1); }
function turnOffReminders() { return notifications.disable(); }
```

Each method returns an object with a `state`. Use `notifications.status()` to
refresh the switch. Only `enable()` can open the game confirmation dialog.
It requires a foreground Activity and a grant. While confirming, status is
`pending`. Refusal, dismissal or pausing during confirmation leaves it
`disabled`. An accepted choice is `enabled` until disabled, observed loss of
access or Activity recreation. Pause suspends posting. A new confirmation
attempt within 30 seconds returns `throttled`.

- `show(id, title, body)` submits immediately to the low-importance Game
  reminders channel. Use integer slots 1–4. Reusing a slot replaces its
  reminder. Title and body allow 1–80 and 1–320 UTF-8 bytes respectively.
  Use nonblank plain text without control characters or sensitive data.
  Invalid IDs, types, ASCII controls, malformed Unicode and overlong text
  throw a TypeError. The host can also return `invalid` for rejected input.
- `submitted` means Android accepted the call. Display depends on OS policy
  and player settings. A post is limited to once per five seconds across
  slots (`throttled`). Reminders can remain after pause and request a
  ten-minute timeout. There is no scheduling, remote push or tap action.
- `cancel(id)` requests removal even after permission loss (`cancelled`,
  including an empty slot). `disable()` clears consent and requests removal
  of all four slots. Neither operation touches other notifications.
- Valid calls on other platforms return `unsupported`. Android can return
  `inactive`, `blocked` for app or channel settings, `unavailable` for a
  service failure, or the permission states described above. On older
  Android versions a player may need to re-enable notifications in Settings.
  Keep a visible in-game fallback.
## Camera thumbnail

Import `photo` and `permissions` from `judas`. Enable Camera in the Android
project settings. From an Enable button call `permissions.request("camera")`.
After a grant, call `photo.capture()` from a separate player tap. The game
asks for confirmation before launching the system still camera. Players can
cancel either step. Never retry or open prompts from the frame loop.

- Capture returns `{state}`. Only `pending` starts a request. Other outcomes
  include `busy` (a permission prompt, capture or unread image), `inactive`,
  `unavailable`, `undeclared`, `notRequested`, `denied` or `revoked`.
- Poll `photo.read()` in `uiUpdate`. Wait through `pending` or `inactive`.
  A terminal read consumes the result. Handle `cancelled`, `invalid`,
  `unavailable`, `revoked` or `idle` without changing the UI. Desktop and
  web return `unavailable`. Activity recreation loses the request.
- `ready` supplies `width` and `height` (16 each) and `rgb`, 256 row-major
  0xRRGGBB numbers from the center square, top left first. Read once while
  resumed. Leaving again drops unread pixels. Keep pixels local and transient,
  outside saves, logs and network messages.

[PhotoSwatch.js](../../tests/android/PhotoSwatch.js) uses the center sample
to set a panel background. The data is not a registered texture. Judas requests
only the camera app's decoded thumbnail (at most 512 per side and 1 MiB,
absent MIME or JPEG/PNG), ignores URIs and writes no photo file. Camera apps
control their own retention and may omit the thumbnail.

## Import one Android text document

Call `documents.openText()` from a player action. The Android system picker
shows openable `text/*` documents. No manifest permission is needed. Judas
reads only the selected `content://` URI and never requests a persistent grant.
Treat the returned text as untrusted data and validate it before applying it.

```js
import { documents } from "judas";

export function chooseNote() {
    return documents.openText().state;
}

export function saveNote(text) {
    return documents.createText(text, "Travel notes.txt").state;
}

export function checkNote() {
    const result = documents.take();
    if (result.state === "ready") return result.text;
    return null;
}
```

After `pending`, poll `documents.take()` during updates. The picker pauses
play and reading runs on a worker. A second open returns `busy` until the
terminal result has been taken. A successful result has `state: "ready"`,
`text` (strict UTF-8, including any BOM) and `bytes` (0 to 65,536 inclusive).
Back returns `cancelled`. Other terminal states are `invalidUri`, `tooLarge`,
`invalidUtf8`, `error` (including provider failure or revoked access),
`inactive` (lost foreground before launch) and `unavailable` (no picker).
The next take returns `idle`. Opening while paused returns `inactive`.
Activity destruction or process death discards the request and any result.
On desktop and web both methods return `unavailable`.

## Export one Android text document

Call `saveNote(text)` above from a player action. On Android API 26 or
newer, `documents.createText(text, title)` opens Create Document with MIME
`text/plain`. The player chooses the provider and destination and can
rename the suggestion or cancel. The default suggestion is `Note.txt`.
Use a 1–60 character ASCII stem starting with a letter or digit, followed
by letters, digits, spaces, underscores or hyphens, then lowercase `.txt`.
The title is only a suggestion. No path or destination URI is accepted.

A start returns `pending`, `busy`, `inactive` or `unavailable` as for import.
Bad argument types return `invalidArgument`, unsafe suggestions return
`invalidTitle`, unpaired surrogates return `invalidUtf8`, and more than
65,536 UTF-8 bytes returns `tooLarge`. Empty text is valid. Desktop and
web return `unavailable`. Only a pending request needs polling.

Import and export share one slot. Use one update handler to poll
`documents.take()` and dispatch by state. After export, `written` reports
the exact byte count in `bytes` after the worker closes the stream.
Back returns `cancelled`. Other outcomes include `invalidUri`, `writeDenied`
(missing or revoked grant), `writeFailed` (including provider close errors),
`error`, `inactive` and `unavailable`. Taking a terminal result frees the slot.
The picker can pause the game. Destroying the Activity drops the result and
requests cancellation. A provider may finish a write already in progress.
Only the returned writable content URI is opened, once, in truncate mode.
A failed or interrupted transfer may leave a partial document. There is
no automatic retry, deletion, persistent grant or cloud sync guarantee.

## Foreground microphone meter

Import `microphone` and `permissions` from `judas`. Declare `microphone` in the APK.
From a visible button, request only `permissions.request("microphone")` if needed.
After a grant, have the player tap again to call `microphone.offer()`. It never
asks for permissions or opens audio itself. A native button confirms each use
within 15 seconds. Cancel or `microphone.stop()` dismisses the offer or stops input.
Keep a non-mic control available. Never initiate from startup or resume.

Poll `microphone.read()` while confirming or active. Only `ready` supplies
`rms` (0–1 linear full scale, not calibrated loudness). `confirming` awaits
a decision and `listening` awaits samples. Android may supply silence.
The host reduces mono PCM16 immediately and clears its scratch buffer.
No audio files, history, recognition or transmission. At most 250 nonblocking
reads of 320 samples over five seconds. Repeated offers cannot extend a session.
Pause, window focus loss and destruction cancel it. Resume requires fresh consent.
Handle `inactive`, `expired`, `stopped`, permission states, unsupported formats
(`unsupported`), device/start failures (`unavailable`) and read failures (`error`)
by clearing the display. Desktop and web return `unavailable`.
See [the meter behaviour](../../tests/android/meter/Meter.js) for an example.

## Android permissions and foreground GPS

Import `permissions` and `gps` from `judas`. Choose the APK declarations in
[Android permissions](../ANDROID.md#per-game-permissions). On desktop and web
these methods return `state: "unavailable"`. Keep the touch or mouse controls.

`permissions.status(name)` reads access without prompting. Call
`permissions.request(name)` only from the player's feature action, then poll
status after returning from Android. Names are `location`, `camera`,
`microphone`, `notifications`, `internet` and `vibrate`. Unknown names throw.
The result has a `state` and `precision`. A state can be `undeclared`,
`unavailable`, `notRequested`, `pending`, `granted`, `denied` or `revoked`.
One dialog can be open at a time. Other requests return their current status.
Revoked means this install observed a grant and later lost it. For location
check precision too. A downgrade leaves the grant in place with
`precision: "approximate"`. Other values are `precise` and `none`.

```js
import {permissions, gps} from 'judas';

// Call enableGps from the feature button, then poll in uiUpdate.
let waiting = false;
function enableGps() {
  permissions.request('location');
  waiting = true;
}
function poll() {
  if (!waiting) return;
  const access = permissions.status('location');
  if (access.state === 'pending') return;
  waiting = false;
  if (access.state === 'granted' && access.precision === 'precise')
    return gps.start();
  // Keep the game in touch mode for every other outcome.
}
```

`gps.start()` listens for foreground satellite fixes only with a precise grant.
It never opens a dialog. `gps.read()` observes the session. `gps.stop()` and
pausing the Activity discard all positions and detach the listeners. Start
again after resuming if still wanted. No last-known position is imported.

Only `state === "ready"` supplies a satellite fix at the top level. Each fix
has latitude and longitude in degrees, horizontal accuracy in metres,
`ageMs` and monotonic `sampleMs`. Polling twice can return the same sample.
An invalid or out-of-order observation clears that source. A sample older
than ten seconds is `stale`. Other states include `inactive`, `disabled`,
`listening`, `invalid`, `approximate` and access failures. Apply the game's
own age, accuracy and bounds checks before using a fix.
[Android accuracy is an estimate](https://developer.android.com/reference/android/location/Location#getAccuracy()).

For a map preview, opt in with `gps.start({estimates: true})`. This also
requests available Android network and fused (API 31+) updates. The system
may use Wi-Fi or mobile services. The game requires no additional permission
or library. `reading.estimate` is optional, has the same fix fields plus
`provider` (`network` or `fused`), and can exist while GPS is still
`listening`. It cannot set `ready`. Keep the estimate separate from any
gameplay requiring satellite confirmation. Starting with the same options
keeps the session. Changing the option starts a fresh one.

Use `sessionMs` to explain a long wait. `satellitesSeen` and
`satellitesUsed` appear only with recent Android satellite status. An absent
count means no telemetry. Zero is a reported count. See the
[Android providers](https://developer.android.com/reference/android/location/LocationManager)
and [Rift Patrol](../../projects/portal_trail/README.md) for a working example.
