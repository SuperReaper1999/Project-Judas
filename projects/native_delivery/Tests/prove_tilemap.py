"""Exercise both original Tilemap Workshop scenes and isolated save roots."""
from pathlib import Path
import os
import sys
import tempfile

from player_trace import require, run_trace, samples

os.environ["JUDAS_TRACE_SCRIPT_STATE"] = "1"

output, native, source = sys.argv[1:]
project = Path(__file__).resolve().parents[2] / "tilemap_workshop"
reference = None
for player in (native, source):
    launcher = Path(player).resolve(strict=True)
    root = Path(tempfile.mkdtemp(prefix="tilemap-", dir=output))
    print(root, flush=True)
    for folder, pattern in (("Assets", "*.js"), ("Scenes", "*.judas")):
        for source in (project/folder).glob(pattern):
            require(source.read_bytes() == (launcher.parent/"Impact"/folder/source.name).read_bytes(),
                    "changed export " + source.name)
    def run(name, count, commands):
        return run_trace(launcher, root, reference, name, 1, count, commands)

    trail = run("trail", 185, f"""EXPECT_SCENE Scenes/main.judas 1
AXIS move_x 1 35 116
ACTION jump 1 82 83
SCREENSHOT 32 {root}/start.png
SCREENSHOT 150 {root}/collected.png
SAVE_SLOT test-tileproof 160
WAIT_SERVICES save 30000 160
""")
    require(trail[32][0] < -7 and trail[110][1] > 2 and trail[150][0] > -3, "missed route")
    if not reference:
        require([e["value"] for e in samples(root / "trail.trace")
                 if e.get("operation") == "sessionSet" and e["key"] == "stars"] == [1],
                "expected exactly one collection")
    restored = run("restore", 25, f"""LOAD_SLOT test-tileproof 0
WAIT_SERVICES save 30000 0
EXPECT_SCENE Scenes/main.judas 1
SCREENSHOT 18 {root}/restored.png
""")
    require(restored[0] == trail[160], "saved state differs at restore")
    drift = max(abs(a-b) for row, prior in zip(restored,trail[160:]) for a,b in zip(row[:3],prior[:3]))
    print("max post-restore position delta vs uninterrupted",drift,flush=True)
    require(drift < .001, "post-restore crate settling exceeded one millimetre")
    run("transition", 64, f"""LOAD_SLOT test-tileproof 0
WAIT_SERVICES save 30000 0
ACTION top_view 1 10 11
WAIT_SERVICES scene 30000 11
EXPECT_SCENE Scenes/village.judas 12
SCREENSHOT 24 {root}/village.png
ACTION side_view 1 36 37
WAIT_SERVICES scene 30000 37
EXPECT_SCENE Scenes/main.judas 38
SCREENSHOT 58 {root}/return.png
""")
    saved = run("save-action", 50, f"""ACTION top_view 1 3 4
WAIT_SERVICES scene 30000 4
EXPECT_SCENE Scenes/village.judas 6
AXIS move_y 1 10 29
ACTION save_game 1 34 35
WAIT_SERVICES save 30000 34
SCREENSHOT 40 {root}/saved.png
""")
    loaded = run("load-action", 20, f"""ACTION load_game 1 4 5
WAIT_SERVICES save 30000 4
EXPECT_SCENE Scenes/village.judas 6
SCREENSHOT 12 {root}/loaded.png
""")
    require(loaded[4][:3] == saved[34][:3], "authored save action did not restore player")
    if reference:
        for image in ("start", "collected", "restored", "village", "return", "saved", "loaded"):
            name = image + ".png"
            require((reference/name).read_bytes() == (root/name).read_bytes(), name+" differs")
    reference = root
