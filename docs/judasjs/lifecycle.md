# Choose a callback and manage ownership

Initialize per-instance data before starting work. Run authoritative gameplay in fixed updates. Read the finished pose for presentation. A rendered frame can contain several simulation ticks. Reacquire scene handles on load and release external registrations on teardown.

## Module model

Registered `.js` assets are ES modules. The [prepared Linux editor and
compiled player](compiled-projects.md) run generated C++. Import
`'judas'` for engine primitives. Relative `./` and `../` imports must resolve to
registered script assets. Other bare imports, absolute paths, Node and browser
modules are unavailable. Source modules are limited to 1 MiB. Modules are cached
once per world. Module globals are shared between instances in that world.
Each scene and Play session starts with fresh module state even on a native
code cache hit. [Deliberate reload](../SCRIPT_DEBUGGING.md#deliberate-edit-and-reload)
replaces the compiled modules and optionally retains bounded instance JSON
state while keeping the physical world. It runs constructors and start anew.
Use save and restore for checkpoint semantics.

Default-export a constructible class. Each enabled authored slot creates its own
instance with `{entity, properties, restored, initialState}`. `restored` is true for modern
save restoration. `initialState` is bounded prefab construction data or null;
it is not automatically copied into `this.state`. See [spawn construction](entities.md#worldspawnprefab-construction-options).
Slot IDs are stable identities, distinct
from order. The constructor runs before restored `state` is installed. Do not
make constructor side effects depend on saved state.

```js
export const properties = {
  rate: {type: 'number', default: 2},
  active: {type: 'boolean', default: true},
  label: {type: 'string', default: 'Counter'}
};
export default class {
  constructor({entity, properties}) {
    this.entity = entity;
    this.props = properties;
    this.state = {count: 0};
  }
  start(dt) {} // new-game or legacy-delta startup
  restore(dt) {} // modern slot load; saved state is already installed
  fixedUpdate(dt) { if (this.props.active) this.state.count += this.props.rate * dt; }
}
```

`properties` is an exported plain schema; supported types are `number`, `boolean`,
`string` and (authoring) `entity`, usually declared as `{type:'entity', default:null}`; scripts
receive null or a safe Entity wrapper (see [entity references](entities.md#references-and-physicalpresentation-consumers)).
Non-null authored entity values/defaults use `{entity:'decimal-stable-id'}`,
not an Entity instance or display name. `PropertySchema` describes these authored
values; `ScriptContext.properties` contains the resolved wrappers.
Supply matching defaults: a default is required whenever the authored
values omit that field. Authored values may override declared fields;
unknown fields/type mismatches fault the slot. The inspector edits those values,
not JS source. Asset references may be string properties. There is no exported
`Behaviour`, decorators or component scripting DSL.

Inspector metadata evaluation runs top-level module code in a no-world VM. Keep
top-level code declarative; importing `judas` is fine, calling its world API there
fails (logging is allowed). Stop/Play starts fresh; script-debugging also provides deliberate
editor script-session reload. Source edits never trigger automatic hot reload.

### Live Inspector fields

Native Editor Play reuses the `properties` schema read during construction.
Each exposed key addresses one writable data field. By default the Inspector
looks for an own field on `this`, then an own field in `this.state`, then the
original constructor properties object if the script retained it. This works
with aliases such as `this.props = properties`. Specify `live` to choose the
source when more than one copy exists. The key has to match exactly.

```js
export const properties = {
  ammo:       {type: 'number', default: 12, live: 'instance'},
  heldHeight: {type: 'number', default: 1.05, live: 'properties'},
  offHandY:   {type: 'number', default: 0, live: 'state'},
  seed:       {type: 'number', default: 17, live: false}
};

export default class Carrier {
  constructor({properties}) {
    this.props = properties;
    this.ammo = properties.ammo;
    this.state = {offHandY: properties.offHandY};
  }
  fixedUpdate() {
    this.ammo = Math.min(this.ammo, 30);
    // Read this.props.heldHeight and this.state.offHandY when posing the prop.
  }
}
```

Use `live: false` for startup-only inputs. A declaration marked `static: true`
is also excluded from live editing. Class statics, module bindings, private
fields, getters, proxies, inherited values and arbitrary object paths are
outside this interface. Only finite numbers, booleans, strings and entity
references or null are editable. Missing or incompatible cells stay unavailable.

[One-off edits and temporary locks](../EDITOR_GUIDE.md#tune-a-running-script)
affect the selected running instance between callbacks. Locking preserves
ordinary assignment results while subsequent reads see the held value, even
within the same callback. A lock belongs to the data cell. Replacing the state
object, retiring the field or replacing the instance ends that lock. No lock
is serialized. Copying a value to the scene changes the input a future instance
will receive. Initialize the corresponding field from that input when it should
persist across Play sessions.

## Callbacks and order

All callbacks are optional and synchronous. Return normally; do not return a
Promise. Call an async helper and handle its result inside the callback
when needed. Top-level await is unsupported.

### Dispatching async work during startup

A module can serve multiple slots. Its dependencies evaluate synchronously
before construction, including on a fresh load. Put per-slot initialization
in `start` and rebuild temporary fields in `restore`. The native JudasJS
global `queueAsyncTask` schedules an async helper for the current microtask
checkpoint and returns `undefined`.

```js
export default class {
  constructor() { this.state = {score: 0}; }
  start() {
    queueAsyncTask(async () => {
      this.state.score = await Promise.resolve(10);
      this.label = String(this.state.score);
    });
  }
  restore() {
    queueAsyncTask(async () => {
      this.label = String(await this.state.score);
    });
  }
}
```

Pass a direct async function. Ordinary functions (even ones returning a
promise), bound functions, proxies and async generators throw a synchronous
`TypeError`. The task receives no arguments and no receiver. Use an arrow
to capture the instance. Tasks and ordinary microtasks share FIFO order
and the same budget. Once the queue drains, the engine checks task promises
in dispatch order. The first rejection or still-pending result faults the
slot as a microtask error. Handle recoverable errors inside the task.

Await all work that must finish here. The check covers only the returned
promise. It cannot roll back writes, cancel outstanding operations or
prevent a separately retained promise from settling later. Avoid passing
pending work between slots. Use normal async helpers with explicit rejection
handling for work that spans callbacks. Only plain saved state survives
a world load.

### Run setup after queued work succeeds

Use `queueAsyncTask.after(setup)` to run synchronous setup once all dispatches
in the current batch fulfill. For example, stage values in locals so a failed
task cannot publish half a level configuration.

```js
export default class {
  constructor() { this.state = {score: 0}; }
  start() {
    let points, multiplier;
    queueAsyncTask(async () => { points = await Promise.resolve(5); });
    queueAsyncTask(async () => { multiplier = await Promise.resolve(2); });
    queueAsyncTask.after(() => {
      this.state.score = points * multiplier;
      this.label = String(this.state.score);
    });
  }
  restore() { this.label = String(this.state.score); }
}
```

Registration returns `undefined`. Pass a direct ordinary function, method or
arrow. The callback gets no arguments or receiver and must return `undefined`.
It runs even if there were no tasks. Ordinary jobs, including jobs added while
draining, run first. The engine checks dispatched promises in dispatch order,
then calls the setup callbacks in registration order. Work queued by setup
runs in the next batch at the same checkpoint, under the same job and
instruction limits.

A thrown job, rejected or pending dispatch, or exhausted budget skips unstarted
setup. A setup exception or invalid return faults the slot and discards the
remaining callbacks and queued work. Earlier effects and independently retained
promises are unaffected. Keep the setup finite and within the current callback's
allowed operations. Loading a world skips `start`. Save plain data and rebuild
temporary fields in `restore`. No jobs or suspended frames are saved.

### Microtasks within a callback

`queueMicrotask(fn)` and Promise reactions run in FIFO order after the
outermost callback returns and before the engine visits the next slot. The
same checkpoint follows construction, including initial module evaluation.
A job queued by a job joins the end of the queue. Jobs run with the same
slot, phase permissions and instruction budget. An exception escaping a
microtask or exceeding 4,096 jobs faults that slot and discards its pending
work. Exceptions in Promise handlers reject the resulting promise. Attach
a rejection handler to observe failures.

A pending promise may settle in a later callback. Its reactions run under
the callback that settles it. Keep gameplay work with its owning slot.
Keep pending tasks, functions and promise objects out of saved state.
Reloading the world discards them. There is no background thread, timer
service or wait across simulation ticks implicit in a microtask.

| Callback | Actual boundary and argument |
|---|---|
| `start(dt)` | Once before the first UI/frame/fixed callback that reaches this slot; not guaranteed to begin in fixed mode. |
| `restore(dt)` | Replaces `start` for a modern loaded slot, after saved `state` is installed; reacquire handles/UI here. No implicit fallback to `start` if absent. |
| `uiUpdate(dt)` | Each interactive outer frame, including while a modal UI pauses gameplay. |
| `onUI(event)` | UI input events, before gameplay input; broadcast to live scripts. |
| `update(dt)` | Active gameplay frame, before that frame's fixed-step catch-up. |
| `presentationUpdate(dt, alpha)` | After fixed-step catch-up, before the interactive view/audio/world draw. Runs also on zero-step frames and while UI pauses gameplay. Alpha is the same [0,1] interpolation fraction used by rendering; `dt` is outer-frame seconds. |
| `onOriginShift(event)` | origin-shift: after a nonzero native chart commit, before fixed scripts; only already-started live/healthy slots. Position caches may subtract `event.delta`; fixed-only writes stay forbidden. [Coordinates and lifetime](planetary-terrain.md#onoriginshiftevent--explicit-script-caches). |
| `fixedUpdate(dt)` | Before ordinary fixed-step force/physics advance; zero or several calls per rendered frame. |
| `onCollisionEnter/Stay/Exit(event)` | Fixed-step authoritative contact delivery after physics/motor/pose publication. |
| `onTriggerEnter/Stay/Exit(event)` | Same event boundary; sensors generate no physical response. |
| `onFracture(event)` | Logical owner's scripts after fixed-step fracture topology publication, outside solver loops; see [event data](fracture.md#onfractureevent). |
| `onSignal(event)` | Explicit subscribed lane: fixed after contact/fracture publication, or UI after UI input before gameplay. Queued and bounded; see [signals](signals.md). |
| `destroy(dt)` | Slot removal/disable or ending the VM; last callback delta is passed, not a teardown timestep. Faulted instances skip this callback. |

Order within normal callback phases is ascending entity ID, then authored slot
vector order. This is callback scheduling order, not a guarantee that the physics
world has already consumed another script's intent. `start` (or modern-load `restore`) precedes the first phase reaching
an instance, not a global start-all-before-any-update barrier. Callback lists are snapshots: destroying an
entity invalidates its wrappers immediately; synchronization later retires its
slot and calls `destroy` if not faulted. Spawned script instances enter at the next
synchronization boundary, which can be another fixed step in the same outer frame.
Do not promise one-render-frame delayed spawning.

UI runs before gameplay, consumes logical actions sharing physical bindings, and
visible enabled modal documents pause gameplay/fixed accumulation. The frame
closing a modal is also withheld from gameplay. Physics steps call `fixedUpdate`
and advance the authoritative world once. Ordinary motors/poses publish after
physics. [IK/physical-animation opted-in pose/physical owners](animation-ragdolls.md#referencefinal-phase-and-composition)
prepare motor/reference/IK and drives before physics, then resolve physical pose
afterward. Contacts dispatch after the completed fixed state; a joint read inside
`fixedUpdate` cannot observe a future solve from that same step.
Transitions are requested during callbacks and applied only after the outer
application frame returns. No world teardown occurs inside `scenes.load()`.

`time.fixed` is true in fixed callbacks, contact and fracture delivery; false in
frame/UI callbacks, including presentation. Character velocity/acceleration setters enforce fixed mode (contact
callbacks technically qualify too). Prefer submitting intent in `fixedUpdate`;
contact intent applies after the current motor step. Forces are not phase-guarded,
but use fixed callbacks to avoid frame-rate-dependent repeated force accumulation.
Read relative mouse delta in frame updates, not once per catch-up step.

Sample input/look policy in `update`; resolve physics intent in `fixedUpdate`;
then publish camera/cosmetic transforms in `presentationUpdate` using
`entity.presentedTransform`. The final phase does not sample another simulation
step. Motor/rigid-body translation and quaternion orientation share the existing
previous/current render interpolation. `entity.transform` stays authoritative in
all phases. This avoids a fixed-step camera following an interpolated model, or
a model copied before its motor moves. Interpolation intentionally presents up to
one fixed step behind simulation, as the renderer already does. Cosmetic followers
should have no physical body; pose writes on bodies are teleports, not rendering.
Only presentation reads use alpha; fixed queries/forces must use actual physics.
kinematic authority/kinematic-command writes explicitly reject presentation callbacks;
they advance through PhysicsWorld, not a render-following transform assignment.

The scripted screenshot harness calls presentation with `dt=0` and its draw alpha;
standalone and editor Play use the ordinary interactive phase. This callback is
not a second input/physics update, a smoothing filter or a thread. As with `update`,
callbacks can call exposed APIs, but fixed-mode motor setters reject this phase.
Pausing freezes simulation; scripts should avoid advancing visual game timers if
that is their desired menu policy.

## Failures and budget

First module/constructor/callback failure records entity/slot/asset/phase/stack
and faults that instance until its VM is restarted. Other slots continue. A
faulted slot does not receive `destroy`. Legacy delta capture omits faulted slots;
modern save-slot capture rejects missing required script records rather than silently
saving an incomplete world.
Module globals are still shared; error isolation is not independent VMs per slot.

The VM has 64 MiB managed memory, 512 KiB stack and a default 10,000 interrupt-poll
budget per invocation. This bounds runaway JS, not wall time or indivisible native
work. Standard synchronous language facilities exist, but no Node filesystem,
DOM, timers, networking, npm, promise pumping or JS worker API is supplied.
Scripts are trusted project code, not a security sandbox. `__judas` is an internal
native dispatch function; `globalThis.console` aliases the public logging object.

## Modern save restoration

The constructor context includes `restored`; restored construction has
`initialState:null`. Loaded script state is installed before `restore(dt)`, which replaces `start(dt)` for modern slots. Reacquire handles and UI in restore; do not replay new-game side effects. [Save contract](saves.md). Legacy delta restoration retains its historical lifecycle.

<a id="owned-signals-m73-candidate"></a>

## Owned signals

[Signals](signals.md) are transient slot-generation-owned subscriptions and queues.
Register in both start and restore through a shared helper, preserving restored facts.
Constructor/module evaluation cannot publish; teardown only permits unsubscribe.
Retirement/fault cleans ownership without relying on destroy. Signal handlers emitted
during a drain wait for a later eligible lane boundary. Fixed signals wait while
paused; explicit UI signals run while modal input owns gameplay. Save capture does
not flush/persist signals. Existing observation callbacks retain their ordering.

## Online sessions

[Network](network.md) polling runs at the outer input boundary, including paused UI.
A host publishes accepted remote logical edges before the fixed input snapshot,
then replicates after authoritative fixed simulation and contact callbacks. Clients
run script input/presentation without a duplicate authoritative physics step.
Close the session before scene/save operations or deliberate script reload.
After an offline script reload, Stop/Play establishes a fresh content baseline
before hosting/joining. Session teardown releases peer input players and HUDs.


## Observe readiness without assuming it

[The ownership/readiness walkthrough](../DEVELOPER_WORKFLOWS.md) includes a small
editable SDK project. A published entity or active region does not guarantee that
its project-owned registration has occurred. Register transient services in both
start and restore, remove them in destroy, and keep only durable data in state.
UI/presentation can invoke initialization while the physical simulation is paused.
The editor Runtime Inspector observes native script phases without capturing JSON
or calling gameplay methods; callbacks-started is not a universal resource-ready flag.

For active fault snapshots and the development/editor fault banner, see
[script diagnostics](scripting-diagnostics.md). Callback exceptions still stop
the owning slot; these tools improve visibility without resuming faulty code.
