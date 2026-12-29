# Crawler Haul Course

Open `Crawler_Haul_Course.judasproj` and press Play. Drive the empty electric site dumper over the yellow crossbars, climb the grey ramp to the raised loading pad, then descend and brake. The ramp rises 9 cm over 3 m. The HUD shows the current controls, signed left and right roller speeds, and the number of loaded suspension rows.

| Control | Drive mode (default) | Independent levers |
| --- | --- | --- |
| W / S | Forward / reverse | Left bank forward / reverse |
| A / D | Turn left / right, including a pivot at rest | — |
| Up / Down | — | Right bank forward / reverse |
| M | Switch to independent levers | Switch to drive mode |
| Space | Brake both banks | Brake both banks |
| K / L / R | Save / load / restart | Save / load / restart |

Drive mode mixes travel and turn into two bounded lever requests. For example, W+D drives the left bank while the right bank brakes. Select independent levers for direct control of both motors. S+Up pivots left and W+Down pivots right. A saved game remembers the selected mode.

## Running gear

The scene uses the sampled-belt crawler's six native suspensions, two electric sources and four optional lower-run stations. Each bank has a UV-mapped shell with 22 repeating tread marks around its perimeter. Eight pitches pass per signed revolution of its physical middle roller. Each render sample interpolates the two measured wheel angles across their wrap. The belt markings continue when the roller spins during a skid. Each gold hub stripe is a child of its own native roller, so it follows that roller's suspension and rotation.

The shell follows the chassis. Its markings represent belt travel on a fixed outline. Ground forces still come from the selected wheel or lower-run witnesses. The sample has no articulated links, belt sag or continuous belt collision. The two yellow crossbars are 5 cm wide and 3 cm above the deck. The graded loading area uses static colliders matching its visible slabs.

`Assets/Scripts/levers.js` owns the controls, HUD and material phase. Its four entity properties bind each material instance to the corresponding middle wheel. The hub stripes need no script.

## Repeat the checks

Run the native course gate and both earlier crawler checks from the repository root.

```sh
python3 scripts/prealpha_validate.py --build-dir /path/to/build \
  --test construction-crawler --test construction-crawler-belt --test construction-crawler-haul \
  --output /tmp/haul-checks
```

For a standalone game, run `judas_export --native projects/crawler_haul_course/Crawler_Haul_Course.judasproj /tmp/haul-export`.

### Opt-in rough yard check

From the repository root, generate a separate project in a fresh directory and run the
loaded keyboard route with the native test binary. Open the generated project to drive it.

```sh
work=$(mktemp -d)
python3 projects/crawler_haul_course/rough_yard.py "$work/yard"
build/judas_construction_crawler_tests "$work/yard/Rough.judasproj" "$work/slots" --rough
```

This fixture represents a secured 200 kg gravel bag as fixed added mass on the
850 kg box chassis. The skip, bag and straps are visual. The box still defines
the mass distribution, with no separate cargo motion, raised centre of mass,
restraint simulation or load rating. The stock controls request 2.3 m/s straight
ahead. The original start bars and grade remain in place. Five staggered slabs
rise 6.5–8 cm above the deck or pad, followed by a full-width 5.5 cm crossbar.

The gate measures loaded contact points on each new surface, static weight,
roll, lane drift and braking. It pulls onto the level apron before reversing
using both independent levers. Loaded stationary pivots are **unsupported**.
The gate checks that opposite motor torques are applied and records the
resulting stall in both control modes. The original empty haul test still
requires successful turns in both directions. The loaded test reloads at the
first loaded contact on the right pad slab and during the independent pivot request.
A powered free-fall control checks for false support and traction. This is one
specific load and path on discrete contacts. Other loads, speeds, obstacles
and arbitrary gaps remain unqualified.

### Gravel Delivery • optional rolling-turn exercise

From the repository root, generate a fresh editable game with
`python3 -B projects/crawler_haul_course/delivery.py build/gravel-delivery`.
Open `build/gravel-delivery/Delivery.judasproj` and press Play.

The task is to stage a secured bag in the green bay, then reverse clear.
Hold W over the slabs, brake with Space after the final crossbar and resume.
While travelling forward, steer right with D at yellow, straighten at white
and steer left with A at blue. Brake inside the green markings before the
red edge. Reverse with S, then brake. K/L saves and loads. R resets.

This game configuration uses one fixed 200 kg load on the 850 kg body,
the original 640 N·m motors and a 2.3 m/s travel request. Turn while rolling
on the level apron. The route does not require a stationary pivot. The HUD
uses position cues, not automatic steering. On target means the chassis
centre is within one metre per axis of the bay centre, speed below 0.03 m/s
and at least four loaded rollers. The markings have no collision. There is
no unloading simulation, variable payload or real equipment rating.
