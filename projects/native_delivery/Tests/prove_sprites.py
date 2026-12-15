"""Check the unmodified Sprite Animation Workshop in both exported players."""
from pathlib import Path
import os
import sys
import tempfile

from player_trace import require, run_trace, samples

os.environ["JUDAS_TRACE_SCRIPT_STATE"] = "1"

output, native, source = sys.argv[1:]
project = Path(__file__).resolve().parents[2] / "sprite_animation_workshop"
reference = None
for player in (native, source):
    launcher = Path(player).resolve(strict=True)
    root = Path(tempfile.mkdtemp(prefix="sprites-", dir=output))
    print(root, flush=True)
    for folder, pattern in (("Assets", "*.js"), ("Scenes", "*.judas"), ("Assets", "*.judassprite")):
        for source in (project/folder).glob(pattern):
            require(source.read_bytes() == (launcher.parent/"Impact"/folder/source.name).read_bytes(),
                    "changed export " + source.name)
    def run(name, entity, count, commands):
        return run_trace(launcher, root, reference, name, entity, count, commands)

    crate = run("strike", 197, 130, f"""ACTION interact 1 60 61
SCREENSHOT 58 {root}/idle.png
SCREENSHOT 70 {root}/interact.png
SCREENSHOT 98 {root}/after.png
""")
    require(all(abs(row[7]) < 1e-5 for row in crate[50:71]) and crate[71][7] > 2.8 and
            crate[-1][0] > 1.8, "missing or mistimed interaction impulse")
    main = run("player", 1, 155, f"""AXIS move_x 1 40 74
ACTION jump 1 52 53
AXIS move_x -1 94 120
SCREENSHOT 48 {root}/run.png
SCREENSHOT 68 {root}/jump.png
SCREENSHOT 109 {root}/left.png
""")
    require(main[48][7] > 2 and main[55][8] > 4 and main[109][7] < -2, "movement or jump failed")
    run("scenes", 1, 100, f"""ACTION rotated 1 4 5
WAIT_SERVICES scene 30000 5
EXPECT_SCENE Scenes/rotated.judas 6
SCREENSHOT 35 {root}/rotated.png
ACTION topdown 1 44 45
WAIT_SERVICES scene 30000 45
EXPECT_SCENE Scenes/topdown.judas 46
AXIS move_y 1 51 67
ACTION save_game 1 80 81
WAIT_SERVICES save 30000 80
SCREENSHOT 90 {root}/topdown.png
""")
    run("restore", 1, 36, f"""ACTION load_game 1 4 5
WAIT_SERVICES save 30000 4
EXPECT_SCENE Scenes/topdown.judas 6
SCREENSHOT 22 {root}/loaded.png
ACTION platformer 1 29 30
WAIT_SERVICES scene 30000 30
EXPECT_SCENE Scenes/main.judas 32
""")
    if not reference:
        def state(name, phase):
            rows = [e["state"] for e in samples(root / (name + ".trace")) if e["owner"] == 1
                    and e.get("phase") == phase and "footsteps" in e["state"]]
            require(rows, "missing " + phase + " trace")
            return rows[-1]
        strike = state("strike", "fixedUpdate")
        require((strike["strikes"], strike["impacts"]) == (1, 1), "expected one strike and one impact")
        require(state("player", "fixedUpdate")["footsteps"] > 0, "no footstep event")
        require(state("restore", "restore")["footsteps"] > 0, "lost inherited instance state on restore")
    if reference:
        for image in ("idle", "interact", "after", "run", "jump", "left", "rotated", "topdown", "loaded"):
            name = image + ".png"
            require((reference/name).read_bytes() == (root/name).read_bytes(), name+" differs")
    reference = root
