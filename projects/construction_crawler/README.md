# Construction Crawler Yard

Open `Crawler_Yard.judasproj` and press Play. Drive the electric site dumper down the marked lane, brake at a cross line and pivot over it. The open skip points forward. The HUD shows signed roller speeds and the number of loaded road wheels.

| Control | Action |
|---|---|
| W / S | Left bank forward / reverse |
| Up / Down arrow | Right bank forward / reverse |
| Space | Full brake on both banks, including while either lever is held |
| K / L | Save / load the yard slot |
| R | Restart |

Hold **W + Up** for straight travel or **S + Down** to reverse. **W + Down** pivots right and **S + Up** pivots left. A single lever makes a wider arc. Releasing a lever applies 65% brake engagement to that bank. To build a standalone player, run `judas_export --native Crawler_Yard.judasproj <fresh-directory>`.

## How the drive works

The 850 kg chassis carries three independently suspended native wheels on each side. Their steering angles stay zero. Each bank has a reversible electric source on the middle wheel shaft, two 1:1 gear links to the end wheels and a 420 N·m service brake. The source is limited to 640 N·m and 6.5 kW. The project script requests a roller surface speed of 2.3 m/s in travel or 1.15 m/s with opposed levers. Actual spin depends on load, motor response and slip.

The outer belt shells are fixed visual meshes. The wheel centres, wheel spin and skid forces come from the six discrete tread contacts. Surface between the wheel patches provides no extra support. The fixed skip is visual.

## Level-yard qualification

The `construction-crawler` gate exercises the project's keyboard map on the authored 0.80-friction floor. It checks all six wheel loads, chassis clearance, lateral slip and opposing motor torques. In separate runs the crawler travelled 8.55 m straight, reached 2.28 m/s, braked within 0.78 m and pivoted about 54° to either side with under 1 cm of centre drift. It also turned under a single powered lever. The gate reloads a disk slot mid-pivot into a new world and compares the subsequent motion and roller speeds. These measurements cover this empty carrier and level surface.
