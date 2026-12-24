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
SDL_VIDEODRIVER=x11 python3 tools/workspace_storage.py run -- python3 -Bu tests/living_world/qualify.py build/carnage23/native build/community-check
```

Use a fresh output directory. The second command needs desktop graphics and a
matching tools build. It runs Editor Play and a relocated Linux game with
isolated profiles, including two fresh launches from the same unchanged save.
