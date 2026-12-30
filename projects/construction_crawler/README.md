# Drive with two levers

Open `Crawler_Yard.judasproj` in the editor. Start on the level pad and move both sides together. Try a broad turn before attempting a pivot. The visible belt does not supply continuous collision.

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
