"""Run the unmodified Basic Water project through strict and ordinary launchers."""
import sys
from pathlib import Path
from tempfile import mkdtemp
from player_trace import run_trace, require


def swim(parent, launcher, reference=None):
    root = Path(mkdtemp(prefix="source-" if reference else "native-", dir=parent))
    print(root, flush=True)
    rows = run_trace(launcher, root, reference, "swim", 64, 230, f"""
AXIS move_y 1 5 185
SCREENSHOT 3 {root}/walk.png
SCREENSHOT 185 {root}/swim.png
SAVE_SLOT test-swim 229
WAIT_SERVICES save 30000 229
""")
    require(rows[59][6] == 1 and rows[59][2] < 6, "failed to walk along the supported path")
    require(rows[184][1] < -1 and rows[184][6] == 0 and rows[184][0] > 0,
            "missing submerged motion and lateral water drift")
    require(rows[-1][8] > 0, "buoyancy did not reverse the descent")
    restored = run_trace(launcher, root, reference, "reload", 64, 94, f"""
LOAD_SLOT test-swim 0
WAIT_SERVICES save 30000 0
ACTION jump 1 5 38
SCREENSHOT 37 {root}/rise.png
ACTION pause 1 40 41
EXPECT_PAUSED 1 43
SCREENSHOT 43 {root}/pause.png
ACTION pause 1 48 49
EXPECT_PAUSED 0 51
RELOAD_SCENE 61
WAIT_SERVICES scene 30000 61
ACTION jump 1 80 81
SCREENSHOT 90 {root}/jump.png
""")
    require(restored[2][1] < -2 and restored[37][1] > restored[2][1], "failed to swim up after restore")
    require(restored[75][2] == rows[0][2] and restored[90][1] > restored[75][1], "reset or jump failed")
    images = [root / (name + ".png") for name in ("walk", "swim", "rise", "pause", "jump")]
    require(len({p.read_bytes() for p in images}) == len(images), "stale screenshots")
    if reference:
        for p in images:
            require(p.read_bytes() == (reference / p.name).read_bytes(), f"{p.name} differs")
    else:
        require("phase=restore" in (root / "reload.trace").read_text(), "restore callback missing")
    return root


if __name__ == "__main__":
    evidence, strict, source = [Path(p).resolve() for p in sys.argv[1:]]
    swim(evidence, source, swim(evidence, strict))
    print("PASS Basic Water, 324 matching frames, five matching screenshots and fresh-process restore")
