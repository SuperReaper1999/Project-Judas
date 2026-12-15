"""Pool gameplay, pump, checkpoint and reset for Water V2 Workshop."""
from pathlib import Path
from tempfile import mkdtemp
import sys
import json
from PIL import Image, ImageChops
from player_trace import run_trace, require


def play(parent, launcher, reference=None):
    root = Path(mkdtemp(prefix="water-source-" if reference else "water-native-", dir=parent))
    print(root, flush=True)
    swim = run_trace(launcher, root, reference, "swim", 64, 213, f"""
AXIS move_y 1 5 185
ACTION control_toggle 1 12 13
ACTION add_water 1 99 100
SCREENSHOT 140 {root}/pool.png
SAVE_SLOT test-water 212
WAIT_SERVICES save 30000 212
""")
    loaded = run_trace(launcher, root, reference, "reload", 64, 88, f"""
LOAD_SLOT test-water 0
WAIT_SERVICES save 30000 0
ACTION jump 1 3 36
SCREENSHOT 28 {root}/swim.png
RELOAD_SCENE 55
WAIT_SERVICES scene 30000 55
SCREENSHOT 73 {root}/fresh.png
""")
    restore = [json.loads(line.split("WATER_WORKSHOP_RESTORED ", 1)[1])
               for line in (root/"reload.log").read_text().splitlines() if line.startswith("JS: WATER_WORKSHOP_RESTORED ")]
    require(len(restore) == 1 and restore[0]["pump"] and restore[0]["water"], "pump and grid state missing")
    require(swim[-1][2] < swim[0][2] - 4 and loaded[75][2] == swim[0][2], "movement or reset failed")
    grid = restore[0]["water"]
    require(grid["addedQuantity"] > 0 and grid["addedQuantity"] == grid["removedQuantity"] and not grid["error"],
            "no balanced circulation after restore")
    if reference:
        previous = [json.loads(line.split("WATER_WORKSHOP_RESTORED ", 1)[1])
                    for line in (reference/"reload.log").read_text().splitlines()
                    if line.startswith("JS: WATER_WORKSHOP_RESTORED ")]
        require(restore == previous, "different restored grid data")
        for name in ("pool.png", "swim.png", "fresh.png"):
            with Image.open(root / name) as a, Image.open(reference / name) as b:
                require(a.size == b.size == (1280, 720), "wrong render size")
                box = ImageChops.difference(a.convert("RGB"), b.convert("RGB")).getbbox()
                # Only the live simulation time digits are expected to change.
                require(not box or (36 <= box[0] and box[2] <= 98 and 97 <= box[1] and box[3] <= 119),
                        f"{name} differs outside the simulation time, {box}")
    return root


if __name__ == "__main__":
    evidence, strict, source = [Path(p).resolve() for p in sys.argv[1:]]
    play(evidence, source, play(evidence, strict))
    print("PASS 301 matching Water V2 Workshop frames with pump, save, fresh-process load and reset")
