"""Run spatial and planar scripts via the packaged launcher, with isolated storage."""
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
parser.add_argument("--reference", type=Path, help="Compare a mixed export with native evidence")
args = parser.parse_args()
launcher = args.launcher.resolve(strict=True)
root = Path(tempfile.mkdtemp(prefix="physics-", dir=args.output.resolve()))
print(root, flush=True)
tests = Path(__file__).resolve().parent
for script in (tests / "queries.js", tests.parents[1] / "beacon_grove/Assets/patrol.js"):
    if script.read_bytes() != (launcher.parent / "Impact/Assets" / script.name).read_bytes():
        raise RuntimeError(f"changed source {script.name}")


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def rows(path):
    return [line for line in path.read_text().splitlines() if line.split(",")[0].isdigit()]


def run(name, entity, count, commands):
    route = root / (name + ".txt")
    log = root / (name + ".log")
    route.write_text(f"FRAMES {count}\nFRAME_SECONDS 0.016666667\nENTITY {entity}\n" + commands)
    env = dict(os.environ, XDG_DATA_HOME=str(root / "user"), JUDAS_TEST_SCRIPT=str(route),
               JUDAS_WINDOW_SIZE="1280x720", JUDAS_METADATA_TRACE="1")
    for key in ("JUDAS_NATIVE_ONLY", "JUDAS_FORBID_QUICKJS", "JUDAS_TRACE_FIXED", "JUDAS_DISABLE_FIXED"):
        env.pop(key, None)
    if args.reference:
        env["JUDAS_DISABLE_FIXED"] = "1"
    else:
        env.update(JUDAS_NATIVE_ONLY="1", JUDAS_FORBID_QUICKJS="1", JUDAS_TRACE_FIXED="1")
    with log.open("w") as out, (root / (name + ".trace")).open("w") as err:
        subprocess.run([launcher], cwd=launcher.parent, env=env, stdout=out, stderr=err, timeout=90, check=True)
    result = rows(log)
    require(len(result) == count, f"{name}: expected {count} frames")
    contexts = re.search(r"JSON-contexts=(\d+)", log.read_text())
    require(contexts, f"{name}: missing metadata trace")
    if args.reference:
        require(int(contexts[1]) > 0, f"{name}: expected the mixed player")
        reference = rows(args.reference / log.name)
        require(len(reference) == count, "reference length mismatch")
        for i, (actual, expected) in enumerate(zip(result, reference)):
            require(actual == expected, f"{name} frame {i}: {actual} vs {expected}")
    else:
        require(int(contexts[1]) == 0, "metadata VM created")
    return [tuple(map(float, line.split(",")[2:14])) for line in result]


spatial = run("spatial", 4600, 30, f"SCREENSHOT 20 {root}/yard.png\n")
if args.reference:
    require((root / "yard.png").read_bytes() == (args.reference / "yard.png").read_bytes(), "image mismatch")
expected = [(9,.45,8.5), (-9,1,1), (2,1,1), (1,1,1), (0,-9.81,0), (1,1,0)]
require([row[7:10] for row in spatial[:6]] == expected, f"unexpected query results {spatial[:6]}")
print("PASS nearest ray and sphere, normals, filters, overlap, gravity", flush=True)
patrol = run("patrol", 673, 181, """ACTION jump 1 0 1
WAIT_SERVICES scene 30000 0
EXPECT_SCENE Scenes/Patrol.judas 1
SAVE_SLOT test-patrol 70
WAIT_SERVICES save 30000 70
""")
for tick, row in enumerate(patrol[1:], 1):
    require(abs(row[7] - 1.5 * math.cos(tick/60)) < 2e-6, f"incorrect patrol speed at tick {tick}")
require(patrol[90][0] > 1.4 and patrol[-1][0] < .25, "patrol did not turn")
restored = run("restore", 673, 111, """LOAD_SLOT test-patrol 0
WAIT_SERVICES save 30000 0
EXPECT_SCENE Scenes/Patrol.judas 1
""")
require(restored == patrol[70:], "patrol restore diverged")
print("PASS scene transition, 180 patrol ticks, fresh process restore and 110 further ticks")
