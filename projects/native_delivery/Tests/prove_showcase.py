"""Compare native and mixed exports of Hair and Fur Lab or the separate clock test."""
import argparse
import math
import os
from pathlib import Path
import re
import subprocess
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("launcher", type=Path)
parser.add_argument("output", type=Path)
parser.add_argument("--reference", type=Path)
parser.add_argument("--frames", action="store_true", help="Use the staged three-clock project")
args = parser.parse_args()
launcher = args.launcher.resolve(strict=True)
root = Path(tempfile.mkdtemp(prefix="frames-" if args.frames else "showcase-", dir=args.output.resolve()))
print(root, flush=True)
project = Path(__file__).resolve().parents[2] / "hair_fur_lab"
sources = {name: project / name for name in ("Assets/scripts/showcase.js", "Scenes/grooms.judas")}
if args.frames:
    sources = {"Assets/" + name: Path(__file__).with_name(name) for name in ("frames.js", "spin.js")}
for filename, source in sources.items():
    if source.read_bytes() != (launcher.parent / "Impact" / filename).read_bytes():
        raise RuntimeError(f"changed source {filename}")


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def rows(path):
    return [line for line in path.read_text().splitlines() if line.split(",")[0].isdigit()]


def run(name, frames, commands, seconds=".016666667"):
    script = root / (name + ".txt")
    log = root / (name + ".log")
    script.write_text(f"FRAMES {frames}\nFRAME_SECONDS {seconds}\n" + commands)
    env = dict(os.environ, XDG_DATA_HOME=str(root / "user"), JUDAS_TEST_SCRIPT=str(script),
               JUDAS_WINDOW_SIZE="960x540", JUDAS_METADATA_TRACE="1")
    for key in ("JUDAS_NATIVE_ONLY", "JUDAS_FORBID_QUICKJS", "JUDAS_TRACE_FIXED", "JUDAS_DISABLE_FIXED"):
        env.pop(key, None)
    if args.reference:
        env["JUDAS_DISABLE_FIXED"] = "1"
    else:
        env.update(JUDAS_NATIVE_ONLY="1", JUDAS_FORBID_QUICKJS="1", JUDAS_TRACE_FIXED="1")
    with log.open("w") as out, (root / (name + ".trace")).open("w") as err:
        subprocess.run([launcher], cwd=launcher.parent, env=env, stdout=out, stderr=err, timeout=150, check=True)
    result = rows(log)
    require(len(result) == frames, f"{name} expected {frames} frames")
    contexts = re.search(r"JSON-contexts=(\d+)", log.read_text())
    require(contexts and (int(contexts[1]) > 0) == bool(args.reference), f"{name} wrong runtime")
    if args.reference:
        expected = rows(args.reference / log.name)
        require(len(expected) == frames, "reference length mismatch")
        for i, (a, b) in enumerate(zip(result, expected)):
            require(a == b, f"{name} frame {i}: {a} vs {b}")
    return [tuple(map(float, line.split(",")[2:])) for line in result]


if args.frames:
    for name, dt in (("half", ".008333334"), ("double", ".033333334")):
        data = run(name, 24, "ACTION jump 1 4 7\nACTION jump 1 12 13\n", dt)
        steps = 0
        for i, row in enumerate(data):
            steps += row[15]
            presses = int(i >= 4) + int(i >= 12)
            require(abs(row[1] - (i+1)*(1+float(dt)) - 100*presses) < 2e-5, f"update {name} {i}: {row}")
            require(row[2] == i + 1 + 100*steps, f"presentation {name} {i}: {row}")
        require(steps == (12 if name == "half" else 48), f"wrong fixed count {steps}")
        for frame, direction in ((3, 1), (9, -1), (18, 1)):
            require(data[frame][20] == direction, f"boolean motion {name} frame {frame}")
        require(any(abs(row[0] - row[17]) > .001 for row in data), "expected interpolated camera")
        # At integral fixed boundaries the displayed pose lags by one step.
        # Angular velocity increases by 1/60 rad/s each simulation tick.
        angle = (steps - 1) * steps / (2 * 60 * 60)
        require(abs(data[-1][3] + math.sin(angle)) < 2e-5, f"unexpected spin {name}: {data[-1][3]}")
        print(f"PASS {name}: 24 updates and presentations, 2 presses, {steps} fixed steps", flush=True)
    raise SystemExit


camera = run("camera", 195, f"""ACTION close 1 10 25
ACTION far 1 32 49
ACTION close 1 98 111
ACTION close 1 181 192
ACTION snap 1 185 186
SCREENSHOT 6 {root}/wide.png
SCREENSHOT 16 {root}/fox.png
SCREENSHOT 40 {root}/far.png
SCREENSHOT 104 {root}/horse.png
SCREENSHOT 187 {root}/performer.png
""", ".06666667")
for frame, expected in [(16, (-2.55, 1.21, 2.55)), (104, (-.25, 1.6, 2.55)), (187, (2.1, 1.85, 2.55))]:
    require(math.dist(camera[frame][:3], expected) < 2e-6, f"close view {frame}: {camera[frame]}")
require(camera[40][2] == 22 and 5 < camera[6][2] < 7, "far or wide view")
paths = sorted(root.glob("*.png"))
require(len(paths) == 5 and len({p.read_bytes() for p in paths}) == 5, "missing or repeated images")
print("PASS wide, far and all three close views", flush=True)
performer = run("performer", 81, """ENTITY 30
ACTION snap 1 22 23
SAVE_SLOT test-showcase 35
WAIT_SERVICES save 30000 35
""")
for tick, row in enumerate(performer, 1):
    require(abs(row[0] - (2.1 + .24 * math.sin(tick/20))) < 2e-6, f"performer motion {tick}")
restored = run("restore", 46, """ENTITY 30
LOAD_SLOT test-showcase 0
WAIT_SERVICES save 30000 0
EXPECT_SCENE Scenes/grooms.judas 1
""")
# The harness frame counter restarts in the new process. Check it separately.
for i, (before, after) in enumerate(zip(performer[35:], restored)):
    require(before[14] == i+35 and after[14] == i, "unexpected frame counter")
    require(before[:14] == after[:14] and before[15:] == after[15:], f"performer restore diverged at {i}")
print("PASS performer movement, fresh process restore and 45 further ticks", flush=True)
if args.reference:
    for path in paths:
        require(path.read_bytes() == (args.reference / path.name).read_bytes(), f"image mismatch {path.name}")
    print("PASS all telemetry rows and five images match")
