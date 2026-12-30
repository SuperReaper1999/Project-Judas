# Follow a villager’s decision

Open `AI_Workshop.judasproj` in the editor. Watch the first decision before taking control. Compare what the villager knows with what you can see. Change a consideration in the definition and repeat the same situation.

The watch tour starts automatically. It changes needs and applies damage through
ordinary game policy; every action and target is still selected by native scoring.

| Key | Action |
| --- | --- |
| H / T / C | Raise Mara's hunger / fatigue / need for company |
| D | Damage Eli; watch hide compete with patrol |
| F | Close or restock the canteens; eating becomes ineligible or eligible |
| A | Enable/disable the watch tour |
| Space | Pause/resume this demonstration's agents and needs |
| K / L | Save/load the `little-haven` slot |
| R | Restart the scene |

Mara is the warm-coloured villager on the west side. Orange stands are canteens,
the blue bed is rest, the brown garden bench is company. Eli is the blue guard
on the east side. Grey shelter markers are cover, gold markers are patrol points.

The bottom display shows real needs, health, current selected action/target,
completed services and the latest input explanation. In the editor, open the
**AI actions and decisions** tool to inspect eligibility, curves and selection.

## Where to edit

- `Assets/citizen.ai.js`: data-only definition, editable in the AI authoring tool.
- `Assets/guard.ai.js`: the same format with a smaller self-preservation policy.
- `Assets/game.js`: project-owned sensors, movement, effects, controls and saves.
- `Scenes/main.judas`: actors, target entities, physical obstacles and presentation.
- `Assets/hud.judasui`: ordinary responsive UI, without a special AI HUD system.

AI definition modules deliberately contain exactly `export default <JSON>;`.
Other script code belongs in a separate gameplay module. Definitions are normal
tracked Script assets, so existing import/dependency/export ownership applies.
Target identity uses the scene's decimal entity ID strings; no full-width identity
is converted to a JavaScript Number. Every use reacquires a live wrapper.

## What is physical and what is game policy?

Actors move through actual native 2D kinematic bodies. Each desired move performs
an engine shape cast; collision geometry remains authoritative. This little
open courtyard uses direct steering, **not a general path planner**: adding a wall
across a route can leave an actor conservatively waiting. A full game should use
Judas navigation or its own route planner in the action implementation. Utility
scoring does not promise to solve a failed movement action automatically.

Services only progress while physically at the selected target. Completing a meal
consumes pantry stock, rest reduces fatigue, conversation reduces loneliness.
Action callbacks stop their movement on interruption. Partial service progress is
ordinary saved project data. Injury changes facts; native scoring selects cover.

## Save and lifecycle contract

`state` stores needs, health, counters and each agent's explicit `snapshot()`.
A cold load constructs fresh agent objects, restores their native decision state,
and reacquires fresh entity wrappers. Callback closures are never serialized.
The normal `restore` callback does not replay new-game initialization. The script's
`destroy` disposes both agents and releases its view.

Space pauses only this demonstration's agent ticks/needs, not the entire engine.
K/L use normal project saves; their displayed completion/error is authoritative.
Restart intentionally returns to authored defaults, while loading returns to the
saved decision/gameplay state.
