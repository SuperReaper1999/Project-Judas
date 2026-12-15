"""Exercise the unchanged Delivery export across cold launches with isolated saves."""
import argparse
import os
from pathlib import Path
from player_trace import samples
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
               JUDAS_TRACE_FIXED="1", JUDAS_TRACE_SCRIPT_STATE="1",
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
    physics = [row[2:14] + row[25:31] for row in rows]
    events = trace.read_text().splitlines()
    phases = [line.split("phase=")[1] for line in events if line.startswith("CompiledScript owner=675 slot=1 phase=")]
    expected = ["start", "destroy"]
    if name == "load":
        expected += ["restore", "destroy"]
    if name in ("load", "menu"):
        expected += ["start", "destroy"]
    require(phases == expected, f"menu lifecycle {name} {phases}")
    captured = samples(trace)
    return physics, lifecycle(captured, name, 4003), lifecycle(captured, name, 4004)


def lifecycle(events, name, entity):
    states, phases = [], []
    for event in events:
        if event["owner"] != entity or event.get("slot") != 1:
            continue
        phase = event["phase"]
        s = event["state"]
        if phase == "start":
            phases.append(phase)
            continue
        if phase == "restore":
            require(name == "load" and len(states) == 1, "restore ran start")
            phases.append(phase)
        else:
            require(phase == "fixedUpdate" and phases, "callback order")
        if entity == 4003:
            tick = s["steering"]["ticks"]
            row = (s["elapsed"], s["checkpoint"], s["done"], s["steering"]["offset"], tick)
        else:
            tick = s["ticks"]
            row = (tick, s["distance"], s["impact"], s["sender"], s["parcelSpeed"],
                   s["pedals"]["brakingDirection"], s["dropped"])
        if tick == 1:
            require(phases[-1] == "start", "start must precede first tick")
        states.append((tick, row))
    expected = {"load": ["start", "restore", "start"], "menu": ["start", "start"]}
    require(phases == expected.get(name, ["start"]), f"{name} owner {entity} lifecycle {phases}")
    return states


save, a, guide_save = run("save", (tests / "save.txt").read_text(), [5, 75])
require(len(a) == 86 and a[-1][1][1:3] == (1, 0), "expected checkpoint before save")
require(len(list((root / "data").rglob("test-delivery.save"))) == 1, "missing disk save")
load, b, guide_load = run("load", (tests / "load.txt").read_text(), [20, 190, 215])
control, c, guide = run("control", "FRAMES 285\nFRAME_SECONDS 0.016666667\nENTITY 4003\n", [])
# Guide Y velocity carries the query results without engine-only telemetry.
probe = [float(row[16]) for row in control[:11]]
require(probe == [2, 4, 7, 8, 4, 0, -1.25, 2, -2, 5, 11], f"wheel discovery or speed mismatch {probe}")
require(float(control[100][16]) == 101 and any(float(row[16]) == 101 for row in load), "bodyless clock lost on restore")
print("PASS wheels", [4010 + int(i) for i in probe[:4]], "front, speed, linked mount", probe[6:9])
require(all(len(row) == 18 for row in control + load + save), "missing guide physics")
require(abs(float(control[-1][12]) + 2.5) < .01 and abs(float(control[-1][14]) + 21) < .01,
        "guide did not reach configured lane and checkpoint")
require(len(guide) == 285 and len(guide_save) == 86 and len(guide_load) == 233,
        "guide lifecycle length")
require(guide_save + guide_load[2:201] == guide and guide_load[1] == guide_save[-1] and
        guide_load[0] == guide[0] and guide_load[201:] == guide[:32], "guide restore or reset")
require(all(len(row) == 7 and tick == row[0] for tick, row in guide) and
        9 < guide[0][1][1] < 10 and guide[-1][1][1] < .02, "guide failed to reach checkpoint")
require(all(row[2:4] == (0, 0) for _, row in guide[:156]) and
        all(abs(row[2] - 9.6) < 1e-5 and row[3] == 4005 for _, row in guide[156:]),
        "missing, early or incorrect rebound signal")
require(all(row[4] == -12 for _, row in guide[:231]) and
        all(row[4] == 0 for _, row in guide[231:]), "world velocity read diverged")
for name in ("load", "control"):
    observed = samples(root / (name + ".trace"))
    contacts = [e["owner"] for e in observed if e.get("phase") == "onCollisionEnter"]
    signals = [e for e in observed if e.get("operation") == "signalEmit" and e["key"] == "yard.contact"]
    require(contacts == [4005, 4003] and len(signals) == 1 and signals[0]["owner"] == 4005 and
            abs(signals[0]["value"]["closing"] - 9.6) < 1e-5, "expected one rebound signal and one stopped contact")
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

# Capture the axis on the press edge. Releasing the axis before the
# button distinguishes shared state from simply sampling it every tick.
steered, _, pedal_trace = run("input", """FRAMES 285
FRAME_SECONDS 0.016666667
ENTITY 4003
AXIS move_x 1 5 20
ACTION jump 1 10 130
""", [])
require(len(steered) == len(control) and steered[:10] == control[:10], "input timing")
require(all(a[:12] == b[:12] for a, b in zip(steered, control)), "parcel diverged")
shift = [float(a[12]) - float(b[12]) for a, b in zip(steered, control)]
require(shift[120] > .75 and abs(shift[-1]) < .06, "shared lane not latched or released")
print("PASS shared steering displacement", shift[120], shift[-1])

require(all(state[6] == (2 if tick >= 157 else 0) for tick, state in guide),
        "support release count changed")
require(any(state[5] == 1 for _, state in pedal_trace) and pedal_trace[-1][1][5] == 0,
        "opposing pedal direction did not latch and clear")

# Pause controller from Beacon Grove, plus an independent frame/event observer.
for asset in ("pause.js", "pause.judasui"):
    require((tests.parent / "Assets" / asset).read_bytes() ==
            (tests.parent.parent / "beacon_grove" / "Assets" / asset).read_bytes(),
            "pause asset drift " + asset)
run("menu", (tests / "menu.txt").read_text(), [8, 16, 25, 49, 58, 69])
# Round upwards so the accumulator has two full 60 Hz intervals on frame one.
run("cadence", "FRAMES 20\nFRAME_SECONDS 0.033334\nENTITY 4003\n", [])


def observer(name):
    return [tuple(e["state"][key] for key in ("frames", "paused", "resumes", "fixed", "seconds"))
            for e in samples(root / (name + ".trace"))
            if e["owner"] == 4001 and e.get("phase") == "fixedUpdate" and "frames" in e["state"]]


menu = observer("menu")
reset = [i for i, row in enumerate(menu) if row[3] == 1]
require(len(reset) == 2 and reset[0] == 0, "Retry must recreate the menu exactly once")
for segment in (menu[:reset[1]], menu[reset[1]:]):
    require(segment[0][:4] == (1, 0, 0, 1) and segment[-1][2] == 1, "missing Resume or stale menu state")
    require(all(row[2] in (0, 1) and row[0] == row[1] + row[3] and
                abs(row[4] - row[0]/60) < 1e-6 for row in segment), "UI clock or duplicate event")
require(menu[-1][1] == 19, "UI did not run while gameplay was paused")
cadence = observer("cadence")
require(len(cadence) == 40 and all(row[0] == i//2 + 1 and row[3] == i+1
                                   for i, row in enumerate(cadence)), "UI must run once per outer frame")
print("PASS pause, resume, retry, reset, modal UI time and two physics steps per UI frame")
