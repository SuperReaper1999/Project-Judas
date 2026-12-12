"""Run an exported player in three separate processes, with isolated saves."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("launcher", type=Path, help="Absolute or relative player or launcher")
parser.add_argument("output", type=Path, help="Parent for a new evidence directory")
args = parser.parse_args()
launcher = args.launcher.resolve(strict=True)
tests = Path(__file__).resolve().parent
args.output.mkdir(parents=True, exist_ok=True)
root = Path(tempfile.mkdtemp(prefix="delivery-", dir=args.output.resolve()))
print(root, flush=True)


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def run(name, script, shots):
    route = root / (name + ".txt")
    route.write_text(script + "".join(
        f"\nSCREENSHOT {i} {root}/{name}-{i}.png" for i in shots) + "\n")
    env = dict(os.environ, JUDAS_TEST_SCRIPT=str(route), JUDAS_WINDOW_SIZE="1280x720",
               JUDAS_NATIVE_ONLY="1", JUDAS_FORBID_QUICKJS="1", JUDAS_TRACE_FIXED="1",
               JUDAS_METADATA_TRACE="1", XDG_DATA_HOME=str(root / "data"))
    log = root / (name + ".log")
    trace = root / (name + ".trace")
    with log.open("w") as out, trace.open("w") as err:
        subprocess.run([launcher], cwd=launcher.parent, env=env, stdout=out,
                       stderr=err, timeout=120, check=True)
    lines = log.read_text().splitlines()
    require(any("JSON-contexts=0" in line for line in lines), "metadata VM created")
    rows = [line.split(",") for line in lines if line.split(",")[0].isdigit()]
    # Ignore the application frame counter and synthetic clock after a restart.
    physics = [row[2:14] for row in rows]
    states = []
    events = trace.read_text().splitlines()
    starts = [i for i, line in enumerate(events) if line == "NativeFixed callback=start body=4003"]
    require(len(starts) == (2 if name == "load" else 1), "unexpected start count")
    require(starts[0] < next(i for i, line in enumerate(events) if line.startswith("NativeFixed tick=")),
            "start must precede first tick")
    if name == "load":
        require(events[starts[1] - 1] == "NativeFixed start body=4003" and
                events[starts[1] + 1].startswith("NativeFixed tick=1 "), "start outside reset")
    for line in events:
        match = re.fullmatch(r"NativeFixed (tick=|restored ticks=)(\d+) state=(.+)", line)
        if match:
            states.append((int(match[2]), tuple(map(float, match[3].split(",")))))
    return physics, states


save, a = run("save", (tests / "save.txt").read_text(), [5, 75])
require(len(a) == 86 and a[-1][1][1:3] == (1, 0), "expected checkpoint before save")
require(len(list((root / "data").rglob("test-delivery.save"))) == 1, "missing disk save")
load, b = run("load", (tests / "load.txt").read_text(), [20, 190, 215])
control, c = run("control", "FRAMES 285\nFRAME_SECONDS 0.016666667\nENTITY 4003\n", [])
require(len(c) == 285 and len(b) == 233, "unexpected lifecycle length")
require(all(len(row) == 5 and row[4] == tick for tick, row in a + b + c),
        "nested steering counter lost across restore or reset")
require(c[0][1][3] == 6 and 0 < a[-1][1][3] < 1, "lost nested steering offset")
require(b[0] == a[0] and b[1] == a[-1], "cold start or restored state mismatch")
require(a + b[2:201] == c, "state diverged from uninterrupted delivery")
require(save + load[1:199] == control[:284], "physics divergence")
require(load[0] == save[-1], "restored parcel mismatch")
# Reload publishes the authored body at rest before the new slot starts.
require(float(load[199][9]) == 0 and float(load[200][9]) == -12 and
        float(control[0][9]) == -12, "expected scripted launch from rest")
require(float(load[199][0]) == 6 and abs(float(control[0][7]) + .9) < 1e-5,
        "missing first steering correction")
require(.4 < float(save[-1][0]) < .5 and float(save[-1][7]) < -1,
        "save must capture active steering")
require(b[201:] == c[:32] and load[200:] == control[:32], "reset diverged")
finish = next(i for i, (_, state) in enumerate(c) if state[2] == 1)
# The delivery flags and timer latch. Steering still samples every physics tick.
require(all(abs(c[i][1][3] - float(control[i - 1][0])) < 1e-6 for i in range(1, len(c))),
        "nested steering offset differs from the preceding physics position")
require(finish == 231 and all(s[:3] == c[finish][1][:3] for _, s in c[finish:]),
        "timer did not freeze at finish")
require(abs(float(control[finish][0])) < .002, "missed dock centreline")
require(abs(float(control[finish][2]) + 54) < .01 and float(control[finish][9]) == 0,
        "parcel did not stop against the dock")
print("PASS checkpoint, disk restore, completion, reset and uninterrupted control",
      "finish tick", finish + 1)
