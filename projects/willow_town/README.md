# Follow a neighbour through a work day

Open `Willow_Town.judasproj` in the editor. Observe the first routine before interrupting it. Inspect home assignments and work state. Save during an activity and check that resuming does not duplicate its outcome.

## Play

Open **Willow_Town.judasproj** in the current Experimental editor and press Play,
or launch it with the matching `judas` runtime. This requires the AI helpers added
after Alpha v1.1.0; the older published Alpha runtime is not sufficient.

The interface adapts to the editor's small Game view (681×386) and larger
standalone windows. The right sidebar scrolls; use the wheel or keyboard focus
to reach utility scores, experiment controls and shop actions. Header and resident
controls stay outside that scrolling area.

- **Click a person**, or their name along the bottom, to see their needs, wallet,
  job, current decision and native utility scores.
- **Take control** lets you walk that person with **WASD / arrows**. Everyone else
  continues living independently. **Return to AI / Escape** hands control back.
- **Pause / Space** freezes the town's needs and movement. **Speed** switches 1x/3x.
- **Hungry / Tired / Lonely** changes the selected person's needs. These buttons
  change inputs; they do not force the engine's choice.
- **Close shop** makes food unavailable even to a hungry person. **Open shop** and
  **Restock +8** let you watch it become available again.
- **Dismiss** removes the selected employee from their actual position. They must
  find and apply for a vacancy themselves. **Close workplace** also dismisses its
  occupant; reopening creates an opportunity, not an automatic hire.
- **Hiring: open/paused** controls new applications without removing current jobs.
- **Hurt** is a deliberate experiment control: each click removes 45% health.
  Death is permanent in this save; deceased people remain selectable for history.
- **Save / K**, **Load / L** use the `willow-town` slot. Jobs, supplies, money,
  needs, physical positions and decision continuation are saved.

A larger need bar means more urgency. An unavailable score is a rejected
opportunity, not merely an unattractive one. Small score differences do not
necessarily interrupt an action; minimum commitment and switching advantage are
part of the native decision policy. Walking to work and performing work are shown
separately. Selection never changes which character owns a decision.

## Meet the neighbours

| Person | Initial situation | Work effect |
| --- | --- | --- |
| Mara | Baker | Turns available grain into meals |
| Eli | Carpenter | Adds wood to the town supply |
| Nia | Gardener | Produces grain |
| Theo | Shopkeeper | Stocks another meal |
| Ada | Unemployed; courier vacancy available | Applies at the public JOBS board |
| Sam | Park keeper | Maintains the green and earns wages |

A completed work task pays **3 coins**. A meal costs **2 coins** and consumes one
unit of food. Only arriving and spending time at a destination grants its effect.
Work is attractive during the daytime shift; needs can still win. Beds reduce
fatigue, while conversations require a genuinely sensed, nearby resident.
Exclusive leases prevent two people servicing the same food counter or bed at
once. Roles are deliberately small abstractions, not a full production economy.
A person's **current role**, rather than their identity, determines the work effect.

## Employment, health and death

Applications are actual utility actions: an unemployed person travels to the
noticeboard, applies for an open position and gains it only if it remains vacant.
Native leases and a final ownership check prevent double filling. Missing **65
working-time seconds** without completing a task causes dismissal; nighttime does
not accrue absence. Rest, meals and travel therefore compete with job security.
The reason and a bounded employment history are persistent.

These are compressed **town days**, not real human ages: one day is 432 game
seconds. Ages advance through that same game clock. Sam starts at 77 of 80 town
days; younger residents have substantially more time. Old age can kill, as can
injuries or sustained neglect. Severe hunger has a 20-second grace before health
damage, and severe exhaustion a 40-second grace. Eating and resting give actual
health recovery. High need bars do not cause an instant unexplained death.

Death releases employment and resource claims, retires that resident's brain and
sensors, and stops/disables their body. Their corpse and history remain visible;
they cannot earn, eat, apply, be controlled or resurrect on load. There are no
births, newcomers or automatic replacement residents in this version.

Life saves use **version 2 and a separate save identity**. Original-town saves
remain untouched; automatic migration is not provided. A manually supplied old
save is rejected explicitly before creating native decision objects.

## Edit or extend

- **Assets/game.js**: selection, controls, responsive UI, camera, save requests.
- **Assets/life.js**: residents, initial employment, lifespans, vital rules and job definitions.
- **Assets/town.js**: readable game policy, employment, death, service effects,
  cast-checked movement and a small deterministic grid route planner.
- **Assets/citizen.ai.js**: normal editable AI definition. Change action weights,
  curves, commitment or decision intervals in the existing AI authoring window.
- **Assets/layout.js / layout.json**: authored obstacle footprints and targets.
- **Scenes/main.judas**: actual sprites, native planar bodies and destination entities.
- **Assets/hud.judasui**: ordinary project UI. The engine's AI inspector also shows
  all six named agents; this project's coordinator owns them.
- **tools/CreateWillowTown.py** and **tools/CreateWillowTownUI.py** at repository
  root regenerate the original art/world and UI. Pillow and DejaVu are authoring
  dependencies only. Regeneration replaces the generated scene/layout/UI; keep a
  copy of your edits or edit the generators before running them again.

All gameplay rules stay in project JavaScript. Physical walls and furniture block
movement. **Residents intentionally pass one another** so narrow doorways cannot
turn into a crowd deadlock; they remain physical sensing targets, and service
spots still have exclusive ownership. This is a pedestrian policy for this game,
not a change to engine collision or an assertion of crowd-dynamics simulation.
The route grid covers this authored static map. Moving a wall in the editor also
requires updating its planning footprint; real casts still veto blocked movement.
No dynamic navmesh rebuild, combat, construction, online play or full Sims-style
social simulation is claimed.
