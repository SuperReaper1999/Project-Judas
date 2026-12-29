# Community Workshop

This optional project script adds one bounded relationship ledger per NPC.
It works with [Utility AI](../../docs/judasjs/ai.md) and has no engine registration.
From a source checkout generate a new project in a fresh directory.

```sh
python3 -B tests/living_world/prepare.py build/community
```

Open **Community.judasproj** in the desktop editor. Press Play. The west canteen
gave Mara a meal. Only Mara approaches to help. Eli received nothing and waits.
Inspect both agents under **Live decisions**. Open community.ai.js in the AI editor
to tune the competition between assist and wait. The helper and game scripts
are ordinary editable project assets. The generator reuses Little Haven's scene,
art, cast-checked walk and input bindings, with a distinct save identity.

**Try it.** Press H for a second, one-time delivery, K to save and L to load.
F repeats the original event. Trust continues to fade. D removes the target.
Load again and press C to replace the memory with two new encounters.
Both changes leave Mara waiting. Use a fresh save profile for experiments.

## Use in another project

Copy memory.js into Assets and import it as a script. Keep each book in
`this.state` alongside its UtilityAgent snapshot. For example, on fresh start
and then only when the game actually delivers an experience:

```js
import {createMemory, advanceMemory, deliver, trustFor, restoreMemory} from './memory.js';
// start
this.state.book = createMemory('npc-7', 8, 3600);
// fixedUpdate, once per simulated step
const book = this.state.book;
advanceMemory(book, book.tick + 1);
// game event handler, using the original persistent delivery sequence
if (deliver(book, 42, 'shop-9', 'help', 0.4)) {
    // Apply any one-time game effects here in the same saved state.
}
// candidate facts
const facts = {trust:trustFor(book,'shop-9')};
// restore, before ticking the restored agent
this.state.book = restoreMemory(this.state.book,'npc-7',8,3600);
```

Use a stable string identity (1–64 ASCII letters, digits, dot, dash, underscore
or colon). Never recycle IDs between unrelated actors. Use one ordered stream
of positive safe integer sequence numbers per NPC, saved with its producer.
Gaps are allowed. Late, duplicate or out-of-order events at or below the high
water mark are ignored even after eviction. Independent producers need a game
sequencer. A fresh sequence for an old event counts as new. This does not
provide transactions with external services.

The example uses explicitly addressed events. No knowledge spreads by proximity.
For sight-based policy, check AISenses freshness and visibility and decide what
constitutes a new event before recording it. Keep reservations separate and
check entity validity both when scoring and acting. Missing targets can leave
a historical record, never a live handle.

Each ledger retains the last encounter and aggregate trust per target, up to
1–64 distinct targets. Trust fades linearly to zero over the configured number
of fixed ticks. New events add the game's signed delta in [-1,1] to current
trust and clamp at both ends. Reads never refresh age. The oldest updated target
is evicted first, with earlier sequence first on equal ticks. Exact expiry
removes the row. Game code owns time advancement, pause and offline policy.
The example uses 3600 ticks (60 seconds at 60 Hz). The helper validates schema,
identity, settings, chronology, bounds and uniqueness on restore. Change schema
or settings with an explicit game migration. Treat records as read-only.

## Qualification

```sh
node tests/living_world/check.mjs
SDL_VIDEODRIVER=x11 python3 tools/workspace_storage.py run -- python3 -Bu tests/living_world/qualify.py build/native build/community-check
```

Use a fresh output directory. The second command needs desktop graphics and a
matching tools build. It runs Editor Play and a relocated Linux game with
isolated profiles, including two fresh launches from the same unchanged save.

## Witnesses and addressed reports

Build the optional **Community Witness** variant with a separate save identity.

```sh
python3 -B tests/living_world/witness/prepare.py build/witness
```

Open **build/witness/Community.judasproj** and press Play. The west canteen
holds one scripted food drive at tick 30. Mara is 3 m away. Jo is 4 m away
behind the stone wall. Eli is beyond the 6 m sight radius. Each NPC owns its
sensor, ledger and agent. In **Live decisions**, compare all three agents.

- **H** after the drive tells only Eli. Mara assists at the stand, Eli
  investigates at the north meeting point, Jo waits. Repeating H and sending
  the story back to Mara cannot earn another favour.
- **K** saves, **L** loads. **C** replaces Eli's two memory slots with other
  encounters. H cannot revive the evicted story. **D** removes the canteen.
- **T** removes the wall. To see Jo witness the event, use it before tick 30
  (the automated clear control does this at frame 4). Removing it afterwards
  cannot retroactively grant knowledge.

The visible canteen has a matching planar collider in this variant. The game
chooses when the event occurs and which actor to tell. In a fixed callback
call `witnessEvent(book,event,sample,range,delta)` with an immediate, same-owner
[visibility sample](../../docs/judasjs/ai.md) for the event tick. Use
`interval:0`, `visibility:true` and the correct physics dimension. Cached,
stale, unknown, blocked and out-of-range observations cannot qualify. A saved
sample is never evidence of a new sighting. In this example the event time is
scripted and the observation proves sight of the stand, not the meaning of an
arbitrary animation.

Use `reportFor(book,target)` to get a detached message, or null. Only send it
to a chosen live recipient with [signals.send](../../docs/judasjs/signals.md).
Subscribe on start and restore. Before `hearReport(book,senderId,payload,reliability,delta)`,
check the sender, recipient, subject and event type. The receiver supplies
its own signed policy delta. Confidence starts at 1 and each hop multiplies
it by a reliability in (0,1]. Source is the immediate sender, witness is
the original observer. A signal is transient. Save accepted records, never
a queued signal or its session-local number.

Use one common ordered sequence of original event IDs and a shared fixed
tick epoch across participating NPCs. Forward the same sequence unchanged.
Trust starts aging at occurrence. Later delivery never extends its lifetime.
The first accepted account wins, even if a better report arrives later.
The high water mark also suppresses older unseen events. This deliberately
bounded policy suits ordered streams, not arbitrary out-of-order replication.
The example assumes trusted game code, not authenticated reports.

The companion evidence.js imports the unchanged memory.js. Use
`restoreWitnessMemory` on load for either v1 or v2. The original workshop
does not import the companion, preserving its original script fingerprint. Witnessing or accepting a report upgrades that ledger to v2 with
provenance. Older helpers reject v2. Unwitnessed rows cannot be forwarded.
The example's own slot is separate from the P1 game. Adding
the companion to an existing game changes its content fingerprint. Keep the
old build and slot, and use an explicit [Save Evolution](../../docs/judasjs/saves.md)
migration if the game must carry full saves across that change. Ledger
compatibility alone cannot approve a changed world.

Run the same qualification command above with a fresh directory and append
`--witness` to exercise the wall, sharing, cycle, cold-load and eviction controls.

## Autonomous conversations and conflicting accounts

Generate the separate four-person **Community Conversation** project.

```sh
python3 -B tests/living_world/social/prepare.py build/conversation
```

Open **build/conversation/Community.judasproj**, press Play and watch **Live
decisions**. Mara and Jo witness the same market event and disagree about
whether the stall is open. Their interpretations are scripted. The witnesses
independently choose a visible listener using affinity and distance. Mara
speaks first. By default Eli approaches while Ada hears nothing.

- **H** cycles the listeners' reliability presets between favouring Mara,
  favouring Jo and equal trust. Existing reports are re-evaluated. Favouring
  Jo makes Eli head away. With equal evidence he waits.
- **T** starts a new market event and swaps which friend the witnesses
  prefer. A listener must still be visible and close enough. **D** removes
  the stall. **K** saves and **L** loads in the separate conversation slot.
- The first exchange is deliberately quick. The automated test saves at
  tick 60 between the two reports and checks continuation in a new process.

For your own script use [accounts.js](social/accounts.js) alongside the P1
ledger and P2 witness helper. Save one `emptyAccounts()` object per listener
and call `restoreAccounts(snapshot, ownerId, tick)` on load. In a targeted
signal handler check the game channel, participants, live subject and expected
event before calling `accept(state,ownerId,senderId,message,tick,lifetime)`.
Use a direct witness report with the game's signed `claim` (+1 or -1).
Only the original witness can submit it. Keep a sender's delivery marker in
saved state, including when resuming an active Utility action.

`opinion(state,tick,lifetime,reliabilityForSender)` compares the strongest
trusted source on each side, scaled by remaining event life. Positive and
negative values feed separate Utility candidates. Zero means no preference.
In this project evidence expires after 1800 fixed ticks. Keep one shared
simulation clock and increasing event IDs. Each listener keeps only the most
recent accepted event and the first four distinct witnesses in delivery order.
Expired evidence scores zero. The record remains until replaced to prevent
replay. Reports never write relationship rewards. This example assumes trusted
game scripts, fixed participants and one active dispute, with no forwarding
or durable message queue. P1 and P2 assets and save identities stay separate.

Run `node tests/living_world/social/check.mjs` and append `--social` to the
desktop qualification command with a new output directory.

## Learning who to believe

Generate the optional **Community Reputation** variant in a fresh directory.

```sh
python3 -B tests/living_world/reputation/prepare.py build/reputation
```

Open **build/reputation/Community.judasproj** and press Play. Watch Eli approach
the market, see the red shutter and return. Mara said open, Jo said closed.
The second market starts automatically after about six simulation seconds.
With the same two reports Eli now favours Jo and stays away. Ada never heard
the reports. Compare their trust values on the HUD and inspect Live decisions.

**T** announces another event. **F** opens the shutter and announces another
event. Try F on a fresh run to see the opposite outcome. A listener who
stays away may never learn that the stall reopened. **D** removes the stall.
**K** saves and **L** loads. This variant has its own save identity.

The [derived behaviour](reputation/resident.js) uses the P3 agents and
addressed reports. Only the game decides what counts as proof. Every six
fixed ticks an informed listener within the evidence lifetime can check
fresh planar sight within 1.35 m. A visible shutter means closed. Opening
also requires an explicit market change and a visible stall. Missing geometry,
blocked or unknown sight, and another person's account cannot prove either
outcome. The authored claims are scripted. They concern a fixed market state
for one event. Changing the state starts a new event.

[reputation.js](reputation/reputation.js) scores only reports held at the
first verification. Store the returned changes in the listener's script
state together with its receipt. The receipt uses the original event sequence,
separate from the P1 relationship delivery counter. The helper stages a
bounded batch, adding or subtracting the authored weight once per distinct
source. Check the receipt with `checkReceipt` after restoring the ledger and
accounts. Late reports cannot reopen a verdict. This example uses a deliberately
large 0.8 change so one event visibly changes the next choice. Scores age
toward zero. There is no shared reputation service or automatic truth model.

Run `node tests/living_world/reputation/check.mjs` and use `--reputation`
with the desktop qualification command and a fresh output directory. The
test saves before and after verification, starts a new player for each load
and compares the original and resumed trust, decisions and physical positions.

## Personal goals and promises (P5)

Run `python3 -B tests/living_world/commitments/prepare.py build/my-promises` from the checkout with
a fresh destination. Open its Community.judasproj and press Play. Mara collects a meal and carries
it to Eli. Watch the HUD. Press **T** just after pickup to prioritise a rest, **K** to save and
**L** to load. **R** restarts. On separate runs **H** toggles a hold (wait six seconds to miss
the deadline) and **D** removes the counter (impossible, no blame). Try loading a finished run.

[goals.js](commitments/goals.js) accepts up to 16 stable goal IDs per owner. A null recipient
means a private goal. Keep IDs, recipients, priorities, step counts and exclusive deadlines
stable for a save or provide your own migration. Advance simulation ticks before ranking.
UtilityAgent chooses among authored scores, including rest and waiting. The game defines the
promise and verifies pickup, proximity and single parcel ownership before committing each
expected step. Terminal rows stay in the plan. A single coordinator records Eli's receipt
once on transition. Eli knows his own deadline and whether he received the meal. His memory
fades over 36,000 ticks. This example covers one local delivery, without external transactions,
general inventory or automatic social rules.

Run `node tests/living_world/commitments/check.mjs` and use `--commitments` with qualify.py
for the Editor Play and relocated game checks, including fresh processes before and after outcomes.

## Village Shifts (P6)

Generate a separate game with `python3 -B tests/living_world/routines/prepare.py build/my-village`.
Open its Community.judasproj and press Play. Watch for about 25 seconds. At 60 fixed
ticks per second, each compressed day has a 12-second work shift and 8 seconds off.
Mara (west) collects lunch, hands it to Eli at the stall, then tends the garden.
Eli favours the stall while he trusts Mara. A missed delivery can make him
prefer the tree. The HUD shows the chosen destination during travel. Work time
only advances on site. Hunger and fatigue rise in transit and fall during service.

- **H** makes Mara hungry. **T** exhausts her. Try T as she leaves the canteen
  with the meal. The five-second deadline keeps running while she sleeps.
- **D** closes or reopens the garden. The shift continues and no work accrues
  while closed. **K** saves, **L** loads and **R** starts over.
- [routine.js](routines/routine.js) owns bounded integer needs, shift eligibility
  and on-site updates. Pass stable participant IDs, suitable stations and a local
  availability predicate. Advance once per fixed tick, rank with UtilityAgent,
  recheck eligibility and arrival before crediting service. Store the routine,
  agent snapshot and shared clock together. Changing these authored schedules
  or IDs needs a save migration.

The game defines the stations, priorities and one opening promise. Utility AI
chooses the actions. Work time accumulates across shifts. Needs persist across
interruptions, even at dawn. The delivery receipt changes Eli's own memory once.
This is a two-person local example using direct cast-checked walks on clear routes.
It assumes both people exist. It has no stock economy, route planner, offscreen
simulation or daily reissue of the promise. Earlier workshops keep separate saves.

Run `node tests/living_world/routines/check.mjs` and append `--routines` to the
desktop qualification command above with a fresh output directory.

## Garden Partners (P7)

Create a fresh project with `python3 -B tests/living_world/cooperation/prepare.py build/my-garden`.
Open Community.judasproj and press Play. Mara prepares the east bed and asks Eli to
bring his seed. Watch the progress counter while Eli walks over. Both must be
working at their own end for 90 fixed ticks in total. The bed turns green on
completion, one seed is planted and Mara records one experience of Eli helping.

- **R** restarts. Immediately press **C** to give Eli an alternative starting
  memory of a broken promise, or **T** to exhaust him. Compare his choice with
  the ordinary run. These controls change facts supplied to Utility AI.
- Press **T** during planting to interrupt work for sleep. **D** closes or
  reopens the garden. Closure cancels the current request permanently.
- **K** saves and **L** loads. Try both mid-job and after completion.

The [request helper](cooperation/cooperation.js) keeps one addressed job with
stable IDs, an exclusive deadline and a terminal receipt. The two actors share
one authoritative game script, so it delivers the offer directly to Eli's
candidate list. No broadcast or separate signal queue is needed. The game
authors the request, priorities and one seed. Utility AI chooses help, decline,
work or self-care. A trusted helper can still decline if already exhausted.
Once accepted, rest pauses the work. A timed-out or cancelled job keeps the
unused seed with Eli and gives no credit.

The [coordinator](cooperation/game.js) checks both current callbacks and physical
distances before acquiring a short session-local garden lease. It reacquires
on resumed work. Only the transition to done transfers ownership and records
thanks. Keep the job, resource, participant state and social receipt together
in the save. This fixture assumes a fixed pair, clear paths and one plot. It
does not supply general inventory, offscreen scheduling or network arbitration.

Run `node tests/living_world/cooperation/check.mjs` and add `--cooperation`
to the desktop qualification command with a fresh output directory.

## Village Store (P8)

Run `python3 -B tests/living_world/commons/prepare.py build/my-village` with a fresh
destination and open its Community.judasproj. In Play, Ridge visitor Ren asks
Vale for its last ration. Each member scores sharing against their own need.
Vale's public history with Ridge is an explicit game input to the council,
separate from personal knowledge. Mara favours sharing, Eli needs the reserve
and Jo can swing the decision. Watch Ren walk north to the canteen on approval.

Restart with **R** for each variation. Before voting begins (three seconds),
**C** toggles Jo's membership, **H** makes Jo hungry and **T** records one
prior letdown by Ridge. **D** closes or reopens the store. Close during pickup
and wait until the grant expires at nine seconds. **K** saves and **L** loads.

Use commons/commons.js from one authoritative coordinator per allocation.
Give each request a stable ID, freeze 1–16 eligible members and reserve an
exclusive stock pool. Advance the clock before ballots and collection. A strict
majority of the entire roster must agree. Ties and missing majorities keep the
stock. Check physical arrival in the game before calling collect. Persist the
whole allocation and restore against trusted terms, including original stock.
Keep the terminal receipt for replay protection. Do not open a second allocation
against the same goods. This example covers one request and one group
relationship. Needs are authored inputs. There is no general economy, network
arbitration or automatic sharing of private memories.

Run `node tests/living_world/commons/check.mjs` and the workshop qualification
command with `--commons` for the ballot, movement and cold-load checks.

## Village Harvest (P9)

Run `python3 -B tests/living_world/harvest/prepare.py build/my-harvest` with a
fresh destination. Open Community.judasproj and press Play. Eli eats the
last ration. Watch both villagers work the southern plots, restock their
shared pantry and return to their northern counters for meals.

**D** closes or reopens both plots. Work pauses and unfinished crops survive.
**H** makes both hungry. Try this with just one ration left. **K** saves,
**L** loads and **R** restarts. This project has its own save identity.

The host calls harvest/harvest.js once per fixed tick with confirmed arrivals
in stable roster order. Each plot yields one public ration per 90 work ticks.
The pantry holds three. Hunger grows two units per tick up to 1,000. At 800
a resident wants a meal. The hungriest residents have first claim, with
lexical ID breaking ties. Claims are reconsidered during travel. Only physical
arrival spends a ration and relieves 800 hunger. The tick starts with one stock
view, so fresh crops and freed space become available next tick. Simultaneous
production uses roster order for the last space. Restore checks initial stock
plus completed crops minus meals against the saved balance.

This is a two-person, one-resource example with dedicated stations. Crops
enter shared storage directly. A missing counter can block its owner's share.
There is no hauling, trading or offline simulation. This independent example
leaves the council vote in P8 unchanged.

Run `node tests/living_world/harvest/check.mjs` and use `--harvest` with the
workshop qualification command for actual movement and cold loads.

## Market Day (P10)

Generate a fresh project with `python3 -B tests/living_world/barter/prepare.py build/my-market`.
Open Community.judasproj and press Play. Vale has two grain and needs timber.
Ridge has two timber and needs grain. Both protect their last unit. The agents
score trade against waiting using their own community's history with the other.
After both agree, watch the traders walk to adjacent stalls. Nothing changes
hands until both arrive. Each then owns one of each good and records one
positive interaction.

Press **R** between trials. Before exchange, **H** consumes Vale's surplus,
**F** gives Ridge outside grain, **T** damages Ridge's trust in Vale and
**D** closes or reopens the route. Try closing mid-walk and reopening before
the nine-second deadline. **K** saves and **L** loads.

Use one authoritative coordinator for this exclusive lot. Supply both current
decisions and arrival checks together to settle each fixed tick. The balances
derive from initial stores, one-shot outside changes and one dated receipt.
Keep that receipt with the two histories across saves. Never allocate the same
goods to a second lot. This separate scenario uses public demand and scripted
prior experiences. It does not connect separate project saves, simulate hauling,
negotiate prices or implement multiplayer.

Run `node tests/living_world/barter/check.mjs` and use `--barter` with the
workshop qualification command for real movement, interruption and cold loads.

## Harvest Pact (P11)

Run `python3 -B tests/living_world/settlement/prepare.py build/my-pact` with a fresh
destination and open Community.judasproj. Watch Vale eat its only ration and
grow food on the southern plot. Only a surplus can fund the promise to Ridge.
When both traders reach the market the same pantry loses one grain. Ridge
takes that grain home to eat. A kept promise raises trust and enables repeat
business when Ridge is hungry again. Vale also needs to feed itself.

**D** toggles the route. Close it until the promise expires, then reopen.
Watch Ridge refuse even with grain available. **T** freezes or releases the
field without losing progress. **H** makes Vale hungry. **K** saves, **L**
loads and **R** restarts.

One host owns the pantry, market receipts, meals, promise and Ridge's memory.
Vale starts with one grain, Ridge with three timber. Each exchange transfers
one of each and protects one reserve. Use the settlement ledger for stock,
not the standalone P10 fixture's initial balances. Each step settles local
needs before trade. The first deadline is tick 450, the second 1500. The
second demand opens 400 ticks after Ridge eats. Production continues after
the two market windows. The sample has two agents, fixed terms and stations,
no offline progression, shared multiplayer state or migration of old demos.

Run `node tests/living_world/settlement/check.mjs` and the workshop qualification
command with `--settlement` for continuous and interrupted runs.

## Valley Survey (P12)

Run `python3 -B tests/living_world/population/prepare.py build/my-valley` in
a checkout with a fresh destination. Open Community.judasproj and press Play.
**A** takes the camera east, holds for four seconds and returns. Press it again
mid-journey to reverse. **C** toggles all-detailed comparison mode. **K** saves,
**L** loads and **R** restarts. Each HUD line tracks one Vale/Ridge pair.

Three copies of Harvest Pact have independent ledgers keyed by stable district
ID. Local actor IDs are scoped to that district. Utility agents choose every
six simulation ticks with staggered starts. In both modes the same needs,
plans, meal and trade rules run on one local clock. Detailed actions drive the
actual kinematic bodies and cast for obstruction. The survey explicitly assumes
clear static routes, immutable stations and no remote interactions. Distant
bodies are parked with collision and rendering disabled. Logical positions
advance at 6 m/s. The host restores bodies at those positions outside the view
before they become visible. The camera travels at most 0.5 m per fixed step.
Enter detail at 30 m and leave beyond 34 m on the district's slot, designed
for this 16:9 view. This is a camera tour, not a player motor.

One distant district is serviced per tick, up to three local ticks including
the current tick. A returning district finishes any outstanding abstract
steps before the first detailed step. No clock advances during a simulation
pause or while the application is closed. Saving preserves the per-district
tick and any pending work. Hidden actors still occupy scene slots. This
does not unload scene chunks, handle moving obstacles or provide an unlimited
population system. The work bound depends on the fixed roster. Do not enlarge
the roster without reconsidering the batch limit and visibility margin.

Run `node tests/living_world/population/check.mjs` and use `--population` with
the workshop qualification command. Run `python3 -B tests/living_world/population/measure.py
"OUTPUT/relocated game" FRESH_METRICS_DIR` through the storage wrapper.
It compares all-detailed against scheduled in the same export with reversed
order repeats and separate GL profile runs. The all-detailed control shares
the decision cadence and HUD. Neither run measures Z-Night or skeletal rigs.

### Long Valley (optional extended survey)

Generate a separate eight-town project with 16 residents and a separate save
identity. This uses all 16 UtilityAgents allowed in one script slot.
Open Community.judasproj in Play or use the native player. The
controls are unchanged. The HUD follows the three towns closest to the camera.

```sh
python3 tools/workspace_storage.py run -- python3 -B tests/living_world/population/prepare.py .cache/long-valley --extended
node tests/living_world/population/check.mjs .cache/long-valley
python3 tools/workspace_storage.py run -- python3 -B tests/living_world/population/extended.py build/native/judas .cache/long-valley/Community.judasproj .cache/long-check --graphics opengl --size 1280x720
```

The native test uses a fresh output directory. It also accepts Vulkan and
1920x1080. It compares a scheduled tour with an all-detailed control and
a second process loading the mid-tour save. Use a fresh directory per run.

Each fixed tick checks eight rows in ID order. Two towns four districts apart
share a slot. Each can catch up at most four ticks, so at most eight background
pair steps and two handoffs run per tick. The other six towns can take one
detailed step each, giving an absolute combined bound of 14 during mode
changes. At 0.5 m per tick the camera can move 1.5 m during the three ticks
between checks, keeping the 30 m entry threshold outside the 25 m visibility
margin. Parked clocks must match the last slot for their district on load.
Residents keep the same six-tick decision interval and independent ledgers.
This fixed roster still advances each town once per tick on average. It
bounds catch-up bursts and retains the original clear-lane assumptions.

## Mill Survey (P13)

Generate a fresh project in the source checkout.

```sh
python3 tools/workspace_storage.py run -- python3 -B tests/living_world/mill/prepare.py .cache/my-mill
```

Open `.cache/my-mill/Community.judasproj` and press Play, or pass the project to
the native `judas` player. Twelve residents work in three 3D hamlets. Each
grower and trader pair runs its own Harvest Pact. Watch the grower leave the
pantry for the field, meet the trader at the market and return to work. The HUD
shows grain, completed deliveries, meals and one pair's trust per hamlet.

**A** tours east and returns after a one-second stop. Press **A** during travel
to reverse. **T** freezes or thaws the two fields in the hamlet under the camera. Frozen
growers stop producing and can miss their market deadline. **C** toggles full
detail for comparison. **K/L** save and load,
**R** restarts, and **F** prints a state snapshot to the player log. Residents
choose their own actions. The player controls the survey camera, local frost and simulation policy.

The Valley Survey distance bands and three-slot schedule apply to two pairs per
hamlet. Each of the twelve native UtilityAgents keeps its own six-tick decision
cadence. Each town advances every owed tick, including needs, production,
consent, deliveries and memory. In view, the character capsule requests a
horizontal displacement and the game reads the resolved pose and ground
support. Only a pair already standing on the permanent flat meadow can switch
to distant route positions. Its hidden, disabled capsules wake at those positions
after its local clock catches up, outside the 16:9 camera. The physics step
resolves support before the next detailed action checks arrival.

The two market berths and each pair's paths are separated. This policy assumes
the authored clear lanes, fixed targets, static ground and 16:9 camera. Keep
full simulation for obstruction, changing ground, falling, pushing, crowded
crossings, contact triggers, sight checks or player interaction. Recheck the
camera margin for wider projections. Each pair owns its own pantry, promises
and stock. This fixture exercises twelve workers across six small economies.

With a display available, pass the player executable, generated project and a
fresh results directory to each command.

```sh
SDL_VIDEODRIVER=x11 python3 tools/workspace_storage.py run -- python3 -Bu tests/living_world/mill/verify.py build/native/judas .cache/my-mill/Community.judasproj .cache/mill-check --graphics opengl --size 1280x720
SDL_VIDEODRIVER=x11 python3 tools/workspace_storage.py run -- python3 -Bu tests/living_world/mill/measure.py build/native/judas .cache/my-mill/Community.judasproj .cache/mill-timings
```

The first command checks detailed and scheduled tours, local clock lag, native
ground support on return, position, meals, work, receipts and cold continuation.
Repeat with `--graphics vulkan` or `--size 1920x1080` and a fresh results directory.
The second presents one fixed step per frame at 720p and 1080p on OpenGL and
Vulkan, reversing run order on the repeat. Its shorter West–Central–West route
completes the first exchange in every pair. After the measured window it
switches to full detail to compare the same local ticks. Separate instrumented
runs at both sizes on each renderer report main-thread fixed step, script,
native decision and motor-phase time. Native decisions are nested in script
time. Offscreen actors also stop casting shadows. Presented intervals include
the effect of that visibility change.

## Eastern Field Gate (P14)

Generate a fresh project and open its `Community.judasproj` in the editor.

```sh
python3 tools/workspace_storage.py run -- python3 -B tests/living_world/mill_gate/prepare.py .cache/my-gate
```

Press Play. While still in the west, tap **D** to close the northern field
gate at the eastern mill. Tap **A** to tour there. If you close it before the
first crossing, the grower keeps choosing field work but stops at the panel.
If the doorway is occupied, it stays open and the HUD says why. **R** restarts
the demonstration. **D** reopens a closed gate. **K/L** save and load the
gate, clock and residents. This project has its own save identity.

The switch requests a change at the east district's next scheduled slot, at
most three fixed ticks later. The two policies use the same change tick.
While requested, the old geometry remains authoritative. At the end of that
tick the lane clock is current. The switch checks the gate volume against live
collision geometry and checks the last authoritative positions of the lane's
two capsules, including a margin for a single pending motor displacement.
An occupied doorway stays open. On a successful closure, the project restores
the parked pair's motors at those checked positions and inserts the visible
static panel before the next action. While closed, that pair always uses the
native motors, including off camera. Reopening removes the panel and the
ordinary schedule can park the pair again on its supported, clear lane.

This permission is specific to the single authored switch, level meadow, and
separated paths of Mill Survey. Opening the gate restores the entire original
route. Additional moving geometry, unsignalled edits, or shared traffic would
require their own policy. The switch controls only the northern pair. The
southern eastern pair and the other two hamlets retain their normal schedule.

With a display and a fresh results directory, compare closed, all-detailed and
open controls, an occupied closure request and a separate-process load while
blocked. The longer closure makes the first promise expire. An unobstructed
control earns the delivery receipts. Use `--graphics vulkan` or
`--size 1920x1080` to repeat with a different display configuration.

```sh
SDL_VIDEODRIVER=x11 python3 tools/workspace_storage.py run -- python3 -Bu tests/living_world/mill_gate/verify.py build/native/judas .cache/my-gate/Community.judasproj .cache/gate-check
```

## Mill Exchange (P15)

Generate the project in a new folder from the repository root.

```sh
python3 tools/workspace_storage.py run -- python3 -B tests/living_world/mill_exchange/prepare.py .cache/my-exchange
```

Open Community.judasproj and press Play. Watch West's north grower leave the
field with one grain available for sale. Central's north grower brings one
timber earned in its first local sale. The camera follows West to the new
counter on the edge of Central. **Space** toggles following, **A** takes over
with the survey tour, and **H** records a missed promise before agreement.
Try **H** on the way out to see Central visit the counter and refuse West's
terms. **C**, **T**, **D**, **F**, **K/L** and **R** keep their Mill Survey
and Eastern Field Gate functions. This example has a separate save identity.

Watch the grain/timber balances in the HUD. Each grower has a separate native
UtilityAgent. Travel and consent target the exchange berths and the addressed
lot. The agreement requires both growers choosing its terms at their own
supported berths. A later fixed tick can publish the receipt once, move one
grain between the existing P11 pantries and transfer ownership of one earned
timber. The seller retains one grain. Both are unavailable for home work during
the visit. Their clocks and local settlement rules continue. After a sale or
the deadline they resume local actions and West walks home.

The two involved pairs stay in full native detail in this project. The grower
uses the capsule's resolved position throughout the 64 m walk. A blocked
path prevents agreement and expiry eventually ends the meeting. There is one
authored route and one lot. The other four pairs keep their separate markets
and P14 scheduling. This sample adds neither pathfinding nor general pricing.

The P10 2D Market Day fixture already checks two arriving bodies, mutual consent
and a one-shot lot. P11 connects that local receipt to crop production, meals
and memory. P13 and P14 instantiate those ledgers independently per pair.
Here, the shared receipt is the evidence for one outgoing and one incoming
grain on restore. The growers' timber balances derive from local receipts
and the same cross-mill receipt. Loading a slot restores the native actors
and reconstructs the promise and trust history without paying the lot again.

Run the native test with a display and a fresh results directory. Choose
`--graphics opengl` or `--graphics vulkan` and `--size 1280x720` or `--size 1920x1080`.

```sh
SDL_VIDEODRIVER=x11 python3 tools/workspace_storage.py run -- python3 -Bu tests/living_world/mill_exchange/verify.py build/native/judas .cache/my-exchange/Community.judasproj .cache/exchange-check --graphics opengl --size 1280x720
```

The test checks conservation, both native decisions, the route and agreement
positions, a refused trade and the four uninvolved ledgers against the original
P14 project. Separate processes load saves mid-route, between agreement and payment,
and after payment.
