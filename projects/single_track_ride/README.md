# Single Track Ride

Open `Single_Track_Ride.judasproj` in Judas Editor and press **Play**. Hold **W** to start. The raised practice road runs for 59 m ahead of the starting line. Use its centre dashes and edge posts to judge your course. The striped end drops to the lower basin. Press **R** to ride again.

| Input | Action |
|---|---|
| W | Accelerate toward cruise speed. Release to coast. |
| A / D | Aim left / right of the road heading. Release to steer back to a parallel course in your current lane. |
| S or Space | Apply the rear service brake. Braking takes priority over W. |
| R | Reload the starting scene. |
| K / L | Save the current ride / load the saved ride. On load the rider reads the current keys. |

The level chase camera follows the frame. The HUD displays speed, lean direction and magnitude, and which tyres carry load. Try holding **W + A** or **W + D** together from the starting line. With both tyres loaded, steering starts above 4.3 km/h (1.2 m/s) and turns progressively more strongly up to 7.9 km/h (2.2 m/s). Coasting or braking below that range can let the bike tip. It cannot balance itself at a standstill. Its painted markings, rider and frame details are visual geometry.

## Braking on a slippery road

With `assist` enabled above 1.2 m/s, the rider eases the rear brake when the tyre starts to skid or runs short of grip for turning. Keep holding S or Space to let the rider reapply pressure as grip returns. Allow extra stopping distance. In a straight run on a road with friction 0.02, slowing from 3.15 m/s to below 0.15 m/s took 8.32 m with assistance and 7.36 m with assistance disabled. At lower speeds or with assistance disabled, the rider requests the full configured brake torque whenever both tyres carry load.

## Crest practice

Open **Single_Track_Crest.judasproj** and press Play. Hold **W** from the start to climb the 3% approach. Beyond the amber stripe the road descends 3% and falls 1.5% to the left. Try A or D for a few seconds, release to straighten, and brake at the red stripe. This route uses the same keyboard controls, camera and two tyres, with the rear brake set to 32 N·m. At about 3.5 m/s it takes roughly 6 m to slow below 0.15 m/s. The bike can tip if held at rest. R restarts the climb, and K/L use this project's own save slots.

## Authoring

Select **Bicycle frame and rider**. `front` and `rear` refer to the two wheel entities. `play.js` inherits the P2 rider shipped beside it. It reads the project's logical input map every fixed tick. Releasing W clears the automatic cruise torque before the wheel solver runs. The timed demonstration script is absent from this project.

| Property | Default | Effective range |
|---|---|---|
| `steerBearingDeg` | 15° | 0–20° to each side of world −Z |
| `cruiseMps` | 3.2 m/s | 2.5–9 m/s |
| `maxTurnDegPerSec` | 6°/s | 0–8°/s desired yaw rate |
| `rearBrakeNm` | 24 N·m | 0–32 N·m |
| `cameraDistanceM` | 4.3 m | 3–7 m |

For a quicker ride on this deck, set **cruiseMps** to **6** on the frame's script. Hold W, steer briefly, and start braking before the final 20 m. At the default rear brake torque the level-road test took 17.3 m to slow from 5.93 m/s to below 0.06 m/s. At the 9 m/s setting braking alone took 39.2 m. Use a longer road to accelerate, change lanes and brake at that setting.

Use **File → Build & Export** in Edit mode or run `judas_export --native Single_Track_Ride.judasproj <fresh-output-directory>`. Launch the exported `judas` executable to play.
