# `saves` — project-owned save policy

[Save identity diagnostics and recovery walkthrough](../DEVELOPER_WORKFLOWS.md)

Choose **Project Settings → World and persistence → Game saves**. Read the
selection with `saves.mode`. The game decides when to save.

| Setting | Script value | Load behaviour |
| --- | --- | --- |
| Off | `off` | Slot requests throw. Existing files and independent player preferences stay intact. |
| Progress only | `progress` | Return the game's saved JSON object to the running script. Keep the current scene and simulation. |
| Full world | `world` | Capture and restore world, script and session state. This is the default for existing projects. |

## Progress only

Supply a JSON object of up to 64 KiB in `options.progress` on each save. A
missing payload or one supplied to a full-world save is an error. The engine
copies it at request time. Keep game data such as money, day and unlocked IDs
here. Leave out transient entities, live permission state and device positions.

```js
import {saves} from 'judas';
// After earning a reward, store the token and poll saves.status(token).
const token = saves.save('profile', {progress: {cash: 45, unlocks: ['express']}});
// On the next launch, refresh and check saves.exists('profile') first.
// When idle, call saves.load('profile') and poll its own token.
function readProfile(loadToken) {
  const result = saves.status(loadToken);
  if (result?.state === 'failed') throw new Error(result.error);
  if (result?.state === 'completed' && result.progressVersion === saves.progressVersion)
    return result.progress;
}
```

Only completed progress reads expose `progress` and `progressVersion`. A
progress load never changes the scene, session, callbacks or shift. Check the
returned values before applying them. Keep the project's save identity stable.
Scene and asset edits do not change progress compatibility. Active mods must
still match. Progress uses `ProgressSlots` or `EditorProgressSlots` inside the
usual save root, including previous-generation recovery. Switching modes
preserves the other mode's files. There is no automatic extraction of arbitrary
game rewards from a world snapshot.

The independent progress version defaults to 1 and accepts 1 through 65535.
To change the data schema, increment the version. A normal load refuses an
older version. An explicit `saves.load('profile', {migrate:true})` returns an
older object with its original version for game code to upgrade. Validate and
save the converted object to a new slot. The engine performs no implicit
conversion and leaves `migrated` false. Reads of newer versions and writes over
incompatible versions fail. Use explicit deletion only after verifying the
replacement. Text projects use `save-mode "progress"` and `progress-version "2"`.
Named projects use `saveMode` and numeric `progressVersion`.

## Full world

Judas captures and reconstructs engine state. Projects choose the data that
belongs in script `state` and `session`.
See [participation and storage contract](../PERSISTENCE.md),
[lifecycle](lifecycle.md), [scene/session](scenes-state.md),
[streaming](streaming.md), [safe handles](entities.md).

```js
import {saves} from 'judas';
const request = saves.save('slot-a', {name: '日本語 — my game', metadata: {chapter: 2}});
// Poll in a later update/UI callback. Queued is NOT disk-commit success.
const result = saves.status(request);
if (result?.state === 'failed') console.log(result.error);
```

| Member | Result / semantics |
|---|---|
| `save(slot, {name?, metadata?}={})` | Numeric request token. Captures at a later safe frame boundary, not the exact call instant. |
| `load(slot, {migrate?:boolean}={})` | Request token; validates content and builds a private world. Publication replaces the world once. |
| `delete(slot)` | Request token; removes current and previous-good generation of this slot only. |
| `refresh()` | Request token for bounded metadata listing. |
| `list()` | Detached cached metadata array; refresh explicitly after boot. No world construction. |
| `exists(slot)` | Checks cached listing, including incompatible/corrupt entries; not a synchronous filesystem probe. |
| `status(token)` | Detached status or `null` after record retirement (32 requests retained). |
| `cancel(token)` | `true` only while queued/preparing; reading/writing/committed operations cannot be cancelled. |
| `exclude(entity, excluded = true)` | Omit an explicitly ephemeral simple body or visual. Required modern components and references cannot be hidden behind this flag. |
| `reference(entity)` | Stable opaque reference string, or `null` for destroyed entity. Full-width IDs never go through Number. |
| `resolve(key)` | Fresh Entity or `null` if absent/unloaded/destroyed; never loads a region from a getter. |

Slot IDs are 1–64 ASCII letters/digits/underscore/hyphen, not paths. Names are
independent bounded Unicode strings. Metadata and script/session data must use
bounded plain JSON values, not wrappers, functions or closures. One operation is
accepted at a time per project session; conflicting requests/scene replacement
throw a useful busy error. Request records and cached lists do not survive process
restart; slot files do. A caller's entity may disappear while its write completes.

New slot diagnostics record the actual engine build ID rather than a milestone
label. An older envelope without that optional diagnostic reads as `unknown`;
no historical build is guessed. This field is provenance, not migration policy
or a compatibility promise. Unsupported native participants still reject with
their entity/component named, including unsupported global thermal state even
when an actor is marked ephemeral. Failed native capture preserves the caller's
previous complete snapshot; a successful save still uses the normal storage
publication and recovery contract below.

States are `queued`, `writing`, `reading`, `working`, `preparing`, `restoring`,
`completed`, `failed`, `cancelled`. Capture occurs atomically inside the frame
boundary; it is measured but is not a multi-frame pollable phase. Times are
milliseconds; timestamps are UNIX milliseconds. `completed` for a save means
file and directory synchronization finished. A late failure explicitly reports
publication with uncertain durability. Recovery from a valid previous generation
sets `recovered`; corrupt/incompatible/missing/busy errors are not successful loads.

## Load-aware lifecycle

The constructor receives `{entity, properties, restored, initialState}`; modern
restoration has `initialState:null`. It should establish
references/local helpers, not spawn new-game content unconditionally. Saved
`state` replaces constructor defaults before callbacks. Modern loaded slots call
`restore(dt)` **instead of** `start(dt)`, then normal phase callbacks. A missing
restore callback does nothing; start is never replayed as an implicit fallback.
Historical pose-delta persistence is retired.

```js
import {ui, saves} from 'judas';
export default class {
  constructor({entity}) { this.entity = entity; this.state = {score: 0, held: null}; }
  start() { this.reacquire(); /* new-game work belongs here */ }
  restore() { this.reacquire(); }
  reacquire() { this.hud = ui.get('hud'); this.held = this.state.held ? saves.resolve(this.state.held) : null; }
}
```

Use [Check project scripts](../SCRIPT_DEBUGGING.md#check-a-full-world-save-before-playing)
to find setup that may be missing on load. The warning points to the setup
site. Keep values that should survive in `this.state` and rebuild temporary
handles in `restore()`. An empty `restore()` cannot rebuild a handle. Test
with a new slot after editing scripts because the content fingerprint can change.

**Delayed work in a full-world slot.** The [print shop example](../../projects/native_delivery/Tests/print_shop/orders.js)
reserves two sheets at startup. Each ticket has a fixed ID, an allowed operation,
a due tick and a status. Save the batch clock and inventory alongside the tickets
in `this.state`. Advance the clock in `fixedUpdate()` and change the status and
inventory in the same synchronous step. After eight steps one label is printed.
Loading that save leaves four steps until the second label. Calling `cancel(2)`
before then returns its sheet once. Completed and cancelled tickets stay closed.

The example checks the complete pair before enabling any work. A malformed batch
logs a reason and remains inert in the loaded world. This is project policy after
publication. The native reader separately rejects missing, duplicate or unavailable
script slots before publication. Reloading an older valid save rewinds the batch.
The example makes no guarantees for external effects such as sending a real print job.

[Queued async tasks](lifecycle.md) must settle at the callback checkpoint.
An unsettled task faults its slot and blocks required capture. Even a settled
promise is invalid saved data. Store only the resulting plain data. Neither a
closure nor a suspended call is reconstructed. Progress-only projects must supply
and validate their own progress payload. Disabled saves remain disabled.

Run the [standalone check](../../projects/native_delivery/Tests/prove_print_shop.py)
from the repo root with a Linux desktop build containing `judas_export`. Use a
fresh output path outside the checkout. The second command can run with the
checkout and build hidden. Keep the packaged assets for integrity checks.

```sh
python3 tools/workspace_storage.py run -- python3 -B projects/native_delivery/Tests/prove_print_shop.py /tmp/shop-proof --build build
python3 -B /tmp/shop-proof/prove_print_shop.py /tmp/shop-proof
```

Callbacks run after publication. They may reacquire handles/UI/resources and apply
project policy; they must not replay target hits, initial water, starting enemies
or score initialization. Modules/closures/globals/UI focus are new, not serialized.
Required modern state is listed in the participation contract. Unsupported required
legacy state rejects the save explicitly. Save files never execute migration code.
Strict content compatibility is the default; save-evolution optionally accepts explicit, project-authored ordered migrations (below). container 1 timestamp seconds have
an explicit checked upgrade to container 2 milliseconds. Unsupported game or
participant versions reject before live mutation.

Linux runtime slots live in `$XDG_DATA_HOME/judas/games/<identity>/Saves/Slots`
(or `$HOME/.local/share/...`). Local/export namespace is stable across package
moves. New projects receive an authored random `save-identity`, keeping unrelated
same-name projects isolated. Equal legacy project name/filename identities share a
namespace unless an explicit `save-identity` is authored. Copies of an identity
intentionally represent the same game. Editor Play uses `EditorSlots`. Runtime
packages do not need write access to their installed content.

## Deformable/fracture participation/fracture

A scene containing deformables adds a required version-1 `deformables` participant;
fracture fracture scenes require version 2 of that participant, including irreversible
topology/material removal and owned rigid-joint state. Scenes without deformables
omit this participant. It preserves authoritative nodes/velocities, plastic rest state, runtime materials/attachments, enabled/sleep
state. Missing or failed required simulations reject save capture. Runtime handles,
contact candidates and presentation buffers rebuild on restore. Retained independent
region deformables use streaming participant version 2. See [Deformable](deformables.md)
for supported contact, scale and attachment semantics.

## Other modern state and legacy boundaries

Modern slots also retain motor support/motion state and remap the supporting
identity to fresh bodies. Runtime joint limits/motor/spring settings persist;
native handles and most solver caches rebuild. Current captures also retain a
guarded joint continuation context; see below. These guarantees belong to explicit
modern slot save/load, not ordinary scene reload.
Composed projects use the same service with qualified resident/retained region
records.

## participant compatibility

Authored/runtime limb IK settings, visual socket identity, typed entity properties,
physical-material selection/overrides and runtime-created joints use the existing
entity/pose/ownership records. An optional `sleep` participant (version 1) stores
settling state by stable entity identity. Old slots without it reconstruct awake;
new slots include it, with conditional deformable state still checked separately.
The SaveApplication participant assertion changes from 11 to 12 for this additional
chunk, rather than relaxing required participants. Cached GPU matrices/layouts are
not save data. Current integration includes a separate-process save/load check.

## Current pose and motion intent (IK/physical-animation–kinematic)

Modern slots preserve full-body IK configuration/targets and physical-animation
region settings in ordinary entity definitions. The skeletal participant preserves
playback/mixer/layers and source/final poses. Physical authority, pending mode
requests and the mapped articulation are separate participants. Load reconstructs
joint/body mappings and safe handles; solve timings, saturation observations,
previous motion samples and general numerical caches are not serialized gameplay state.
The bounded joint continuation exception below is numerical state, not script state.
Use `restore` to reacquire wrappers and let the next fixed solve publish diagnostics.

Kinematic bodies retain current motion authority/physical state plus durable target
or velocity commands, including the target's remaining duration. Save/load does not
reapply authored initial velocity over a captured command. The legacy pose-delta
`.judasstate` save rejects changed authority/kinematic intent; use modern slots.
[Kinematic reference](entities.md#kinematic-motion) · [Pose/physical reference](animation-ragdolls.md).

<a id="joint-continuation--current-m78-corrective-candidate"></a>

## Joint continuation and legacy compatibility

Joint-bearing modern slots pair articulation participant version 5 (version 4
introduced continuation) with contact participant version 2. They retain actual latched angular-drive commands,
the selected finite-pass joint impulse history, and a separate completed contact
observation with its real epoch/timestep. Safe native handles reconstruct from
existing identities; no contact impulse is replayed and no enter callback is
invented. A changed timestep discards numerical guesses. Changed physical context
invalidates or rejects continuation; malformed/newer/missing paired data rejects
the private restoration before publication. No new JavaScript method is required.

If excluding a transient body omits an otherwise eligible positive completed
contact, the snapshot records that publication as unavailable. It does not
present the remaining subset as complete or empty; the native controller keeps
its ordinary first-sample wait. A genuinely completed empty publication remains
distinct from an unpublished one.

## mutable regions

Slots include committed [Terrain](terrain.md) instance fields/settings. Pending edits
defer capture; cold restore reconstructs actual collision and navigation. Retained
regional terrain and supported primitive construction use streaming archive v9.
Ordinary joints now preserve exact native physical settings (articulation v5) before
strict warm-history validation; moving-owner frame round trips are not used as a
substitute for those settings. Earlier save formats retain their existing contracts.


## Save evolution

Current saves expose separate `content` (SHA-256), `compatibility` (project-owned
contract string) and `contentVersion` (integer; 0 means legacy exact-only).
Container format 4 protects identity metadata and payload with a combined hash;
older containers 1–3 remain readable. Native snapshot/participant versions remain
independent and are validated strictly. A matching name or version never substitutes
for content identity.

```js
import {saves} from 'judas';
// The installed project must explicitly approve this exact source fingerprint.
const request = saves.load('before-update', {migrate:true});
// Poll on subsequent updates. No synchronous world replacement occurs here.
const result = saves.status(request);
if (result?.state === 'completed' && result.migrated) {
  console.log(result.migrationReport); // ordered steps, source/target hashes
  saves.save('after-update');          // source slot is protected in this session
}
```

`SaveRequest` adds `migrated`, `migrationMs` and `migrationReport` (`exact`, an
ordered JSON report, or empty before comparison). Conversion success does not
mean load success: required native resources, geometry, continuation and streaming
contracts must still pass in the private world. Report fields can describe a
conversion whose later native restoration failed. `migrated` therefore only means
a conversion was performed; always inspect `state` and `error`.

`SaveSlot` adds `content`, `compatibility`, `contentVersion`. Cached `status` is a
conservative exact-identity hint, not a migration feasibility or native-restore
certificate. Compare the identities and use the explicit load to get diagnostics.

No save file contains executable migration code. The installed project owns a
bounded `saveEvolution` JSON policy, edited in Project settings or `.judasproj`.
It pins approved source hashes and declares consecutive steps. Supported operations
patch project script/session JSON, rename a registered scene, or update a narrowly
allowed subset of saved scene/prefab metadata and appearance. Native physics
records, IDs, geometry and opaque participants are never rewritten or discarded.
Missing/changed mods reject unless an exact old/new context is explicitly approved
by the installed policy; package trust/dependency resolution still belongs to the
normal mod launcher. No package is installed/enabled by loading a save.

Loading/migrating is read-only on disk. Original source slots survive failures;
a successfully migrated session requires a **different destination slot**.
Ordinary overwrite retains the exact previous valid bytes. `judas_save` provides
inspection, dry conversion, separate-slot conversion/recovery and previous-good
recovery. It does not replace the game's full native restore validation.
See [policy schema, tools, fixtures and boundaries](../SAVE_EVOLUTION.md).

## Active network sessions

Close the [network session](network.md) before saving/loading or replacing a scene.
Requests are rejected before mutation while a session is active; list/delete slot
management remains available. Sockets, peers, input and presentation buffers are
transient. Pending save/scene operations likewise prevent hosting or joining.

## Coordinating lifecycle operations

`saves.busy` is a read-only, allocation-free observation of the project session's
lifecycle gate. It is true during save/load/list/delete work **or scene
replacement**. It does not create a save service merely to query it. This is an
observation, not a reservation: another callback may start an operation afterward.
Concurrent requests still throw the existing busy error. There is no implicit
queue and `ui.quit()` does not flush a save automatically.

When implementing Save & Quit, keep ticking `uiUpdate` while paused, wait for
your particular token to reach `completed`, and show `failed`/`cancelled` to the
player rather than quitting. `!saves.busy` alone does not prove that token succeeded.

`SaveRequest` includes real monotonic-clock diagnostics in milliseconds:

- `elapsedMs`: elapsed since request acceptance, updated at outer boundaries and
  frozen at completion, failure or cancellation.
- `queuedMs`: time awaiting capture/read submission, including identity,
  streaming or resource preparation.
- `identityMs`: duration of the content-hash job consumed by this request.
- `workerQueueMs`: delay between job submission and worker start.
- `waitingFor`: `identity`, `boundary`, `streaming`, `resources`, `worker` or
  `restoration` while pending; empty at a terminal state.

Existing `captureMs`, `workerMs` and `restoreMs` retain their meanings. Timings
can overlap and are not additive. Initial identity work may predate the request;
the job duration is not the same as the request's wait for it. Status polling
does not itself advance these values. Request capture and restoration still
occur only at safe owner-thread boundaries.

The uncapped test harness advances synthetic time much faster than wall time.
A queued save spanning 90 harness frames does not establish a 1.5-second real
save latency. Measure these fields or a wall clock. Content identity continues
to re-read project dependencies; same-size asset edits must still be detected.

Save byte telemetry is obtained from the envelope already encoded by storage;
it does not trigger a second encoding. `bytes` describes encoded data when
available, not a durability guarantee. Check the terminal state/error. For the
latest consumer timing investigation and limits, see
[Hinge save latency](../PERSISTENCE.md).
