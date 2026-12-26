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
