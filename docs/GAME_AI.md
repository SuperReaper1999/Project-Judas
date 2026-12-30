# Give an NPC a choice
<!-- judas-feature: 2.6.0-alpha.1 | Example | Try persistent memories, conversations, promises and daily routines -->

Start with an idle action and a second action that needs a visible target. Inspect the candidates, scores and chosen action before adding movement. Block sight, remove the target and restore a save. Make the game decide what to remember and when to release a reservation. See the [script interface](judasjs/ai.md).

## Start with a selected object

In a script-owned project, select an empty object and open the
Inspector’s **Add gameplay script** section (open by default on a fresh object). Choose **Create AI behaviour**, enter a name, and create it. Judas
creates two normal Script assets in `Assets/Scripts`: a constrained `.ai.js`
definition (decision settings) and a `.js` behaviour (your action code), then
attaches the behaviour in one undoable scene operation.

A fresh 3D object gains a visible capsule and CharacterMotor. Three visible root
markers are wired as patrol, return and cover targets. Place a floor beneath the
actor and press Play. For an existing kinematic native 2D actor the starter uses
its real collider and authored plane. Existing rigid/dynamic ownership is rejected
with an explanation instead of silently converting a vehicle or physical assembly.
The starter moves directly with collision checks; it is not a pathfinder.

The Inspector gives separate **Decision settings**, **Action code** and
**Inspect this NPC** shortcuts. Live decisions can follow the selected object's
actual script ownership. A coordinator's agents remain owned by its coordinator;
Judas does not guess ownership from the visual object an action controls.

The generated patrol/hide example is ordinary readable game code. Send
`signals.send(npc, 'ai.damage', {amount: .6})` from your combat script to see the
hide action compete against patrol. Recovery and movement are script policy.
Target references, cancellation, one-second renewable claims and save restoration
are included. The embedded template is in `src/editor/AIBehaviourTemplate.h`;
no external template package is required. Undo removes scene setup while keeping
created source assets, as with existing editor script workflows.

## Authoring

An AI definition is a normal tracked Script asset with exactly this content shape:

```js
export default {
  "version": 1,
  "name": "Simple guard",
  "interval": 0.2,
  "switchAdvantage": 0.1,
  "actions": [
    {"id":"patrol","weight":0.2,"considerations":[]},
    {"id":"hide","weight":1,"minCommitment":0.4,"cooldown":1,
     "considerations":[{"fact":"health","curve":"inverse","min":0,"max":1}]}
  ]
};
```

Open **Window → AI → AI actions and decisions**. The **Author actions** tab edits this
constrained data format, validates it and saves the same
native definition used by scripts. It does not overwrite arbitrary JavaScript.
Import the module into a gameplay script and instantiate `UtilityAgent` with
project action handlers. Existing Script asset identity, dependencies and export
rules are reused.

Candidates are **action/target pairs**. Supplying three food sources allows target
distance, availability and quality to influence selection. Target strings are
opaque identifiers: AI does not dereference a target, assume a world axis or
teleport an NPC. The project must validate actual entity ownership/lifetime.

## Scores and eligibility

Each consideration normalizes its fact over `min..max`, clamps the input to 0..1,
and applies its response curve. Linear, inverse and power curves cover common
needs; weights and product/mean aggregation are explicit in the definition.
For curve response `r` and positive consideration weight `w`, product uses
`product(r^w)` and mean uses `sum(w*r)/sum(w)`. The action weight multiplies
the aggregate. Inputs normalize/clamp to [0,1]; eligibility remains separate.
Product aggregation makes a zero consideration veto the score. Mean aggregation
allows other considerations to compensate. These express different policies.

Eligibility is separate from score. A missing meal is not a very unattractive
meal: it is an unavailable candidate. Required facts, invalid facts and explicit
project eligibility produce inspectable reasons. Finite, valid sensor inputs are
required; invalid values must not become hidden winning scores.

Ties use lexicographic action ID, then target ID. Commitment, interruptibility
and switching advantage protect the current action while that exact candidate
remains eligible. On a due evaluation a missing or ineligible current candidate
can be replaced even during minimum commitment. Completion or leaving an action
starts its cooldown. Retargeting the same action exempts the newly selected
target from that action-wide cooldown. `finish('success'|'failure'|'cancelled')`
ends the current action and makes the next tick eligible to reevaluate.

The normalized definition allows 1–64 actions, up to 32 considerations and 32
required-fact names per action. A call can contain at most 256 candidate pairs
and 128 numeric facts per pair, subject to the native JSON byte budget.
Required facts must be finite and strictly positive. A missing consideration
fact makes the candidate ineligible. This separates absence from a valid
zero utility. The full [schema and input bounds](judasjs/ai.md) apply to
generated and manually authored definitions.

## Runtime ownership

An agent belongs to its creating script instance. Script retirement, reload and
world destruction cannot leave a native decision object bound to an old owner.
Actions release their own destinations, movement ownership, interaction handles
and temporary state in `stop`. Destroying a target must make the candidate
ineligible or cause a project action failure.

`start`, `update` and `stop` are project callbacks. `finish` reports success,
failure or cancellation; a chosen action may be interrupted according to its
configuration. No native action writes authoritative entity poses. Use existing
CharacterMotor, MK2 forces/kinematic movement, navigation and animation APIs.

AI is authority-neutral: in a network game, instantiate/tick authoritative AI on
the authoritative host. The decision framework does not automatically replicate
arbitrary agent state, project effects or client-side script closures.

## A decision from signal to completion

The [generated Patrol and Hide behaviour](../src/editor/AIBehaviourTemplate.h)
is a small working example of the whole lifecycle.

1. In `start`, the script constructs a named UtilityAgent and a target lease
   scope. It subscribes to the `ai.damage` signal. Its idle policy offers live
   patrol and return markers, with a low fixed weight.
2. A combat script sends a damage signal. On delivery the behaviour updates
   health, a game-owned fact. Nothing invokes UtilityAgent automatically.
   In `fixedUpdate`, the lazy candidate function supplies the two patrol pairs
   and an eligible `hide` pair when health is low and the cover marker is live
   and available. An inverse health curve raises hide's utility.
3. On the next due evaluation, native ranking may select hide. The wrapper
   calls the old action's `stop`, then the new action's `start`, then `update`
   during that synchronous call. The script claims the selected marker and
   reacquires it for movement. If the claim fails or the marker disappears,
   the action finishes as failure. Between evaluations the selected action
   still receives `update` on every supplied tick.
4. Once at cover, the script restores health over simulated time and calls
   `finish('success')` from `update`. The wrapper releases the action through
   `stop`, which clears intent and releases the claim. The next tick can select
   a new action. Inspect the live scores to distinguish a blocked target
   from one that simply ranked lower.
5. The starter stores a native decision snapshot and health in `state`. A
   restored action re-enters `start` on the next tick, resolves fresh handles,
   and reacquires its lease. The toy starter snapshots each tick for clarity.
   Use the persistence boundary and workload guidance below for larger populations.

## Execution and thread ownership

[Simulation.cpp](../src/Simulation.cpp) commits origin changes and runs
navigation before fixed scripts in the normal authoritative step. A navigation
agent's steering is prepared from the currently published pose and destination.
A destination assigned by that step's script is consumed by a later navigation
update. An explicit `navigation.path` call instead performs a synchronous query
at the call site. Fixed scripts publish movement intent before the configured
character/animation/physics work. Physics events and queued fixed signals
publish at their established boundary. These orderings make current script
writes observable to later operations in the same step.

The main-thread script context and the creating entity/script-slot generation
own the bindings. Tick and action callbacks execute synchronously there.
Candidate functions execute only when the wrapper's native due check says they
are needed. That wrapper still crosses the bridge on ordinary ticks, creating
a small result with current clocks, cooldowns and selection. An elapsed step
larger than the evaluation interval does one evaluation and preserves the
interval phase. It does not replay all missed choices. Holding a decision
longer through a larger interval leaves ordinary `update` callbacks running.
Skipping `tick` also pauses that agent's clocks and action execution.

The UtilityAI C++ evaluator is world-independent. Each live instance
mutates its state on each call. A script context can own up to 4,096 agents.
Each script slot defaults to 16. To create agents 17 through 32 in one
slot, pass `32` as the fourth `UtilityAgent` constructor argument on each
of those calls. An agent started from a shared coordinator still belongs
to that coordinator's slot. Shared Detour queries and physics broadphase
scratch require owner-thread access in current world bindings. Worker-backed
asset decode and terrain preparation use immutable inputs and publish through
the normal world owner. Physics cast batches reduce dispatches and repeated
filter work while remaining synchronous. Current AI has no worker VM, job
queue for candidates, native decision scheduler or automatic policy to stop
distant scripts. A future parallel query path needs read-only inputs, separate
query scratch and deterministic result publication.

## Performance and determinism

Tick from a fixed simulation callback. Definitions have an explicit decision
interval; action execution can still run every fixed step. Supply a lazy candidate
function to avoid expensive sensing on non-decision ticks. Cache visibility,
nearby-target and path results as project facts when appropriate: comparing scores
is often cheaper than repeatedly discovering candidates.

Determinism requires identical definitions, ordered inputs and fixed-step calls.
This does not promise cross-platform bit-identical arbitrary JavaScript or physics.
Avoid wall-time-driven sensor state or unseeded random inputs in deterministic AI.
Bounds reject runaway definitions/candidate lists rather than silently dropping
possible winners. Set `initialDelay` in [0, interval] to stagger the first
evaluation deterministically (for example a stable agent index modulo a fixed
number of phases). This release provides per-agent cadence, not a global
wall-clock scheduler or an automatic sensing budget. Projects needing very
large populations should stagger updates
and measure sensing/action cost as well as native decision cost.

No agent means no decision evaluation. The framework does not run an unconditional
world scan or spawn sensors for projects that do not use it.

## Inspection and persistence

The **Live decisions** tab exposes every named runtime agent, independently of
scene selection, with the selected candidate, alternatives, rejection reasons,
consideration contributions and timing state. Inspecting does not change the
winner. Retained diagnostic data is bounded; it is not an unbounded event recorder.

In Play, open **Runtime Inspector**, choose an object and click **Inspect this
object's AI decisions**. Select the script-owned agent in **Live decisions** and
enable **Compare selected action with alternatives**. The comparison shows the
selected score, the highest eligible alternative, its score minus the selected
score, and the native decision reason. A positive difference can occur during a
minimum commitment. Ties among alternatives use the scorer's action/target order.
The first rejected row is an example. See the table for all rejections.

Agent ticks count successful calls to `tick` since construction or restore. The
score tick identifies the last evaluation. If the two differ, the agent has
reused a decision while waiting for its interval. A completed action has only
historical rows. Reselecting a different agent or restoring clears the comparison.

For a delivery queue, include the unavailable candidate at evaluation time so
the inspector can show why it was rejected. Use project keys and generic reasons.

```js
const free = reservations.available("counter");
return [
  {action: "deliver", target: "counter", eligible: free,
   reason: free ? "" : "counter reserved"},
  {action: "wait", target: "queue"}
];
```

This reports what the script supplied at evaluation time. The editor never
queries or renews a lease, repeats a sensor sample, or infers route state.
Revalidate and acquire the counter in gameplay before using it. The comparison
keeps only an observation ID and writes no log or save fields.

Save `agent.snapshot()` inside the script's plain `state`, together with gameplay
progress. During `restore`, create fresh agents/handlers and call `restore` on the
matching snapshot. Definition identity/version checks prevent pretending an old
state is compatible with an unrelated definition. Restore never serializes a
closure or resumes a suspended JavaScript stack. An active action re-enters its
`start` handler on its next tick; handlers must rehydrate existing progress and
must not duplicate one-time rewards.

Regional suspension/reload follows existing script ownership and save boundaries.
Streaming captures ordinary script state before retiring a supported
region. Reconstructed owners get new script slots, native agents, sensors,
claims and navigation handles. Runtime routes and cached perception are
transient. A saved locator can resolve to null if the target is absent or
suspended. Persist semantic destinations, task progress and opaque
`saves.reference` strings, then reissue routes when they can be acted on.
A script using a coordinator owns the agents and leases it creates, even if
another entity is the visible actor. Region transitions cannot retire an
unrelated coordinator's handles on the actor's behalf.

Look up live targets again at execution time. UtilityAgent sees opaque
action/target strings and does not observe entity deletion. Sensors check live
body ownership before reusing observations. Reservations accept arbitrary keys
and have no automatic reference to a deleted target. Pause and unload policy
must decide which elapsed timers advance, which wait and when to reacquire.
Neither physics fidelity nor graphics quality is a substitute for those
decisions. Unsupported required world state still fails the existing
save/streaming contract.

## Optional observations and target ownership

`AISenses` performs bounded-result spatial observations of published physical
entities. Target filters and line-of-sight occluder layers are independent: a wall
need not have the food tag to block the sight of food. A zero/exhausted ray budget
returns `visible: null`, never an invented clear result. Timed cache reuse reports
its original sample time, age and `stale: true`. The cache checks retained
target identity, pose and filters, and invalidates on an origin shift. A
same-tick occluder change can outlive the sample. The candidate limit applies
before the radius filter and distance sort, so a truncated result is an
ordered subset of the inspected candidates. Check targets and time-sensitive
line of sight again before applying gameplay effects.

On a fresh query the sensor can use a previous entity ID to look up a body.
It checks the current published handle, including its generation and world,
before accepting that ID. A mismatch triggers the ordinary ownership lookup.
This scratch space holds at most 256 IDs per sensor. Candidates beyond it
still participate up to the configured `maxCandidates`. This shortcut skips
no spatial queries, distance tests or visibility rays.

`AITargetReservations` provides exclusive world-session target leases. Different
instances are different claimants, including two instances in the same script.
One NPC can claim a bed, meal or work position while others make that candidate
ineligible. Leases use simulation time, support renewal/release and expire; no
wall-clock thread runs. Claims are released on script teardown/fault/reload before
action cleanup. They are transient: after loading, actions explicitly reacquire
instead of reviving saved ownership tokens or duplicating rewards.

These helpers do not decide who deserves a job, consume inventory, discover every
possible kind of target or coordinate a squad. See [API bounds and usage](judasjs/ai.md#optional-sensing).

## Initial boundaries

This is a utility/action framework, not a behaviour-tree graph, GOAP planner,
perception engine, crowd simulator or pathfinding replacement. Long sequences,
job queues, conversations and coordinated teams remain project policy. Exclusive
target leases are available; higher-level allocation/fairness policy remains yours. A chosen
attack still needs valid collision/hit timing; a chosen route can still fail.

Use runtime evidence to distinguish a bad score, missing fact, invalid target,
blocked action and unsupported world lifecycle. Do not assume a plausible-looking
NPC demonstrates save/export or multiplayer correctness.

## System map

```mermaid
flowchart LR
    Q["Native queries, sensing and target leases"] --> F["Game script assembles candidates and facts"]
    E["Game events, needs and schedules"] --> F
    F --> U["Native UtilityAgent validates, scores and selects"]
    U --> X["JudasJS invokes game action callbacks"]
    X --> N["Optional navigation destination and traversal"]
    N --> M["Game movement intent"]
    X --> M
    M --> P["CharacterMotor or physics resolves motion"]
    P --> A["Animation, IK and presentation"]
    P -. "new observations" .-> Q
    X --> S["Game state, explicit AI snapshot and save/region capture"]
```

This is one way to compose the systems. Each connection above is game-owned
unless the corresponding component or call explicitly supplies it. For
example, a script can use a handwritten state machine with navigation or can
use Utility AI for a stationary trader with no motor.

| System | Engine ownership and game-facing entry point | Game responsibility |
| --- | --- | --- |
| Utility decisions | `UtilityAgent` and `UtilityDecision` in [the JudasJS reference](judasjs/ai.md). [UtilityAI.cpp](../src/UtilityAI.cpp) validates and scores data, tracks selection/timers and produces diagnostics. [ScriptUtilityAI.cpp](../src/ScriptUtilityAI.cpp) owns native decision instances for their script slots. | Define what an actor values, offer relevant facts and candidates, choose when to call `tick`, and implement actions. |
| Action execution and events | The [JudasJS wrapper](../src/scripting/library/AI.h) dispatches synchronous action handlers. [Signals](judasjs/signals.md) delivers bounded phase-specific events. Physical events and animation markers have their own subscriptions or callbacks. | Implement action progress, effects and interruption. Signals can dirty observations or trigger game policy. They do not directly wake or reschedule a UtilityAgent. |
| Sensing and queries | `AISenses.sample`, `world.queryTags`, `world.overlap`, and [physics queries](judasjs/physics.md) use published state. `world.lightExposure` queries [direct lighting and collision occlusion](LUCIFER_V2.md), independently of shadow-map quality. | Select target and occluder layers, limits, cadence and meaning. Apply hearing, memory, faction, desirability and threat rules. |
| Target leases | `AITargetReservations` wraps the [world-session lease board](../src/AIReservations.cpp). A scope can acquire, renew, test and release a string key. Capacity and expiry are bounded. | Agree on stable resource keys, revalidate targets, renew only needed claims, and release them when finished. Job fairness and resource ownership remain game policy. |
| Navigation assets and runtime | [Recast/Detour navigation](NAVIGATION.md) provides authored area/profile filters, baked surfaces, source-owned terrain navigation, incremental TileCache obstacles, and links. `navigation.sample/path/raycast` query live surfaces. `entity.navigation` provides a `NavigationAgent` with a destination, progress, optional avoidance and advisory steering. [NavigationSystem.cpp](../src/NavigationSystem.cpp) owns routes and navigation state. | Select destinations and repath policy, handle failed/partial routes, submit movement, cross authored links and call `completeLink()`. Task selection and movement remain game-owned. |
| Physical movement and animation | [CharacterMotor](CHARACTER_MOTOR.md) resolves collision and gravity. Scripts may also use native kinematic/rigid/planar motion. [Animation](ANIMATION.md), animation events, IK and physical animation consume the same authoritative world and pose state. | Convert steering or intent into motion, choose gait/clip, and use animation/contact events to time gameplay. Utility AI does not own a skeleton or solver. |
| Persistence, streaming and fidelity | [SaveService and participants](PERSISTENCE.md) capture published state. [Streaming](WORLD_STREAMING.md) can suspend supported regions, and [native fidelity policy](../src/FidelityPolicy.h) can change the physics representation of eligible managed entities. [RuntimeWorld.cpp](../src/RuntimeWorld.cpp) applies the authored distance policy only when configured. | Keep resumable gameplay data in script `state`, reacquire live handles, and explicitly decide which distant decisions or outcomes to simulate. Physical fidelity policy is separate from scheduling AI callbacks. |
| Authoring and proof | The editor owns definition creation, authoring and live inspection. The [registered suite](../tools/validation/suites.json) covers `utility-ai`, `utility-ai-script`, `utility-ai-editor`, `utility-ai-application`, `ai-sensing` and `ai-sensing-script`. [Little Haven](../projects/ai_workshop/README.md) exercises real decisions, effects, save and lifecycle. | Use the app to qualify your policy with game outcomes and negative controls, such as a removed target or an unreachable route. |

The engine has no general behaviour-tree, GOAP, HTN, squad, dialogue, job
allocation or learned-agent runtime. Detour adaptive avoidance is local guidance
for participating navigation agents. The runtime uses Detour’s avoidance sampler within its own navigation-agent loop.
The engine's 2D physics/sensing APIs support planar actors, while baked
navigation is oriented surface navigation and has no volumetric swimming or
flying planner.
