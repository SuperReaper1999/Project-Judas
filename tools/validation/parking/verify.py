"""Qualify a generated cart or its relocated native export in separate processes."""
import argparse
import json
import math
import os
from pathlib import Path
import re
import subprocess


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def run(args, name, inspections, commands, frames, mode="parking"):
    root = args.output
    size = f"{args.height * 16 // 9}x{args.height}"
    route = root / (name + ".route")
    lines = [f"FRAMES {frames}", "FRAME_SECONDS 0.016666667", "LOG_EVERY 10",
             f"EXPECT_VIEWPORT {size.replace('x',' ')} 14"]
    lines.extend(f"CONTROL key:I 1 {i} {i+1}" for i in inspections)
    route.write_text("\n".join(lines + commands) + "\n")
    env = dict(os.environ, JUDAS_TEST_SCRIPT=str(route), JUDAS_GRAPHICS=args.api,
               JUDAS_WINDOW_SIZE=size, JUDAS_CHALLENGER_HULL_CLOCK="1",
               JUDAS_CHALLENGER_HULL=mode, JUDAS_CHALLENGER_CLOCK_TRACE="1")
    for part in ("data", "state", "cache", "config"):
        env["XDG_" + part.upper() + "_HOME"] = str(root / part)
    cmd = [args.player] + ([args.project] if args.project else [])
    log = root / (name + ".log")
    trace = root / (name + ".trace")
    with log.open("w") as stream, trace.open("w") as errors:
        subprocess.run(cmd, env=env, cwd=root, stdout=stream, stderr=errors,
                       check=True, timeout=240)
    text = log.read_text() + "\n" + trace.read_text()
    backend = "created OpenGL" if args.api == "opengl" else "created Vulkan device"
    require(backend in text and "Scene: Parcel Cart Parking" in text, "unexpected backend or scene")
    samples, events, accepted, retained = [], [], [], []
    for line in text.splitlines():
        if "JS: Cart inspection " in line:
            samples.append(json.loads(line.split("JS: Cart inspection ", 1)[1]))
        if "JS: Service cover mount event " in line:
            events.extend(json.loads(line.split("JS: Service cover mount event ", 1)[1]))
        if "HULL-TRIAL accepted" in line or "HULL-RETAIN" in line:
            values = {k:float(v) for k,v in re.findall(r"(\w+)=([-+.\deE]+)", line)}
            if "HULL-RETAIN" in line:
                retained.append([values["left_m"], values["right_m"]])
            else:
                accepted.append(values)
    require(len(samples) == len(inspections), f"{name}: missing inspection")
    for s in samples:
        require(len(s["ids"]) == 4 and len(set(s["ids"])) == 1 and s["ids"][0] and
                len(set(s["components"])) == 1 and s["revision"] == 1 and s["intact"] == 4,
                "expected one chassis and four intact seams")
    require(retained and all(-1e-6 <= d <= .600001 for pair in retained for d in pair),
            "missing or out-of-stroke geometry")
    require("capacity=1" not in text, "panel budget exceeded")
    if accepted:
        require("HULL-PANEL-BOUND nodes=20 triangles=24 mounts=2" in text,
                "unexpected panel topology")
        clocks = re.findall(r"HULL-CLOCK span=([.0-9]+) expected=([.0-9]+)", text)
        require(clocks and all(abs(float(a)-float(b)) < 1e-7 for a,b in clocks),
                "arrival split omitted or duplicated elapsed time")
    return samples, events, accepted, retained


def verify(args):
    push = "CONTROL key:Space 1 40 42"
    times = [32, 45, 64, 82, 102, 152]
    repeat = ["CONTROL key:Space 1 74 76", "CONTROL key:Space 1 105 107"]
    samples, events, trials, geometry = run(args, "contact", times, [
        push, *repeat, "CONTROL key:K 1 67 68", "WAIT_SERVICES save 30000 67",
        f"SCREENSHOT 32 {args.output}/ready.png", f"SCREENSHOT 152 {args.output}/after.png"], 156)
    require([s["moves"] for s in samples] == [0,1,1,2,2,3], "missing push")
    require(max(geometry[0]) < 1e-6 and min(geometry[-1]) > .001, "no retained shortening")
    require(trials and all(t["work_J"] > 0 and abs(t["work_J"]-t["path_work_J"]) <= .501 and
                           t["finish"] > t["at"] and t["stroke_m"] > 0 for t in trials),
            "missing accounted same-arrival work")
    require(len(geometry) == 6 and max(geometry[1]) < 1e-6 and
            geometry[2] == geometry[3] == geometry[4] and
            all(end > first+.001 for first,end in zip(geometry[2],geometry[-1])),
            "expected two contacts separated by retained geometry")
    require(trials[0]["mounts"] == 2 and trials[0]["wheel_contacts"] == 4 and
            trials[0]["mount_N"] > 0 and trials[-1]["mounts"] == 0,
            "missing wheel and panel participation")
    require(all(len(s["mounts"]) == 2 and all(m["active"] and not m["released"]
                for m in s["mounts"]) for s in samples[:2]), "premature release")
    require(sorted((e["group"], e["cause"]) for e in events) ==
            [("bottom","force"), ("top","force")] and
            all(m["released"] for m in samples[2]["mounts"]), "unexpected clip release")
    z = [s["position"]["z"] for s in samples]
    require(z[4] > z[2]+.25 and z[5] < z[4]-.25, "no separation and return")
    # Compare panel motion relative to the chassis after the return.
    require((samples[-1]["min"]["z"]-z[-1]) - (samples[2]["min"]["z"]-z[2]) > .25,
            "loose cover still follows the front mounts")
    cold, replayed, resumed, cold_geometry = run(args, "cold", [21,41,91], [
        "CONTROL key:L 1 6 7", "WAIT_SERVICES save 30000 6",
        "CONTROL key:Space 1 13 15", "CONTROL key:Space 1 44 46"], 95)
    require(not replayed and resumed and cold_geometry[1:] == geometry[3:],
            "cold geometry changed or old failures replayed")
    errors = []
    for left,right in zip(samples[3:],cold):
        require(left["moves"] == right["moves"] and
                [m["released"] for m in left["mounts"]] == [m["released"] for m in right["mounts"]],
                "restored scenario or clips diverged")
        for key in ("position","min","max"):
            errors.append(math.dist([left[key][i] for i in "xyz"],[right[key][i] for i in "xyz"]))
    require(max(errors) < .1, "cold position divergence")
    result = dict(api=args.api,height=args.height,geometry=geometry,cold_geometry=cold_geometry,
                  trials=trials,cold_trials=resumed,events=events,cold_events=replayed,
                  cold_max_error=max(errors),samples=samples)
    if args.control:
        _, _, rigid, fixed = run(args, "rigid", [32,64], [push], 68, "parking-rigid")
        require(not rigid and max(map(max,fixed)) < 1e-6, "rigid control yielded")
        result["rigid"] = fixed
    return result


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("player", type=Path)
    p.add_argument("output", type=Path)
    p.add_argument("--project", type=Path)
    p.add_argument("--height", type=int, choices=(720,1080), default=720)
    p.add_argument("--api", choices=("opengl","vulkan"), default="opengl")
    p.add_argument("--control", action="store_true")
    args = p.parse_args()
    args.player = args.player.resolve()
    args.project = args.project.resolve() if args.project else None
    args.output = args.output.resolve()
    args.output.mkdir(parents=True)
    result = verify(args)
    (args.output / "summary.json").write_text(json.dumps(result,indent=2)+"\n")
    print(args.api,args.height,result["geometry"],result["cold_max_error"])
