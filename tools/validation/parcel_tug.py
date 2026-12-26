#!/usr/bin/env python3
"""Exercise the Parcel Tug Bay player and its on-disk checkpoint in separate processes."""
import argparse
import json
import math
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


def distance(a, b):
    return math.dist([a[k] for k in "xyz"], [b[k] for k in "xyz"])


def nose(sample):
    return next(seam for seam in sample["seams"] if seam["key"] == "nose-web")


def check(condition, message):
    if not condition:
        raise RuntimeError(message)


def geometry(sample):
    parts = {s["key"]: s["position"] for s in sample["sections"]}
    return distance(parts["foredeck"], parts["battery"])


def run(args, name, project, inspect_at, controls, frames):
    base = args.output
    route = base / (name + ".route")
    width = args.height * 16 // 9
    lines = [f"FRAMES {frames}", "FRAME_SECONDS 0.016666667", "ENTITY 5", "LOG_EVERY 10",
             f"EXPECT_VIEWPORT {width} {args.height} 14"]
    lines += [f"CONTROL key:I 1 {t} {t+1}" for t in inspect_at]
    lines += controls
    route.write_text("\n".join(lines) + "\n")
    env = dict(os.environ, JUDAS_TEST_SCRIPT=str(route), JUDAS_GRAPHICS=args.api,
               JUDAS_WINDOW_SIZE=f"{width}x{args.height}", XDG_DATA_HOME=str(base / "data"),
               XDG_CONFIG_HOME=str(base / "config"), XDG_CACHE_HOME=str(base / "cache"),
               XDG_STATE_HOME=str(base / "state"))
    with (base / (name + ".log")).open("w") as log:
        cmd = [args.player] + ([project] if project else [])
        subprocess.run(cmd, env=env, cwd=base, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=180)
    log = (base / (name + ".log")).read_text()
    backend = "created OpenGL" if args.api == "opengl" else "created Vulkan device"
    check(backend in log and "Scene: Parcel Tug Bay" in log, "unexpected renderer or scene")
    samples, failures = [], []
    for line in log.splitlines():
        if "JS: Tug inspection " in line:
            samples.append(json.loads(line.split("JS: Tug inspection ", 1)[1]))
        if "JS: Service cover mount event " in line:
            failures.extend(json.loads(line.split("JS: Service cover mount event ", 1)[1]))
    check(len(samples) == len(inspect_at), "inspection did not see every sample")
    for sample in samples:
        check(len(sample["sections"]) == 4 and len({p["component"] for p in sample["sections"]}) == 1,
              "main hull lost a section")
        check(len(sample["seams"]) == 3 and all(b["connected"] and not b["broken"] for b in sample["seams"]),
              "main hull interface lost continuity")
    return samples, failures


def verify(args):
    frames = [55, 74, 88, 101, 112, 154, 190]
    dispatch = "CONTROL key:Space 1 65 67"
    lift = "CONTROL key:P 1 117 119"
    baseline, events = run(args, "impact", args.project, frames, [
        dispatch, lift, "CONTROL key:K 1 102 103", "WAIT_SERVICES save 30000 102",
        f"SCREENSHOT 55 {args.output}/ready.png", f"SCREENSHOT 103 {args.output}/yield.png",
        f"SCREENSHOT 156 {args.output}/loose.png"], 195)
    before, after = baseline[0], baseline[-1]
    check(not before["dispatched"] and not before["firstContact"] and nose(before)["work"] < .01 and
          all(m["active"] and not m["released"] for m in before["mounts"]), "bad pre-impact state")
    check(baseline[1]["dispatched"] and not baseline[1]["firstContact"] and nose(baseline[1])["work"] < .1,
          "damage began before physical contact")
    check(after["firstContact"] and after["firstContact"]["section"] == "foredeck", "buffer missed hull")
    shortening = geometry(before) - geometry(after)
    crush = math.hypot(*nose(after)["translation"].values())
    check(.07 < shortening < .16 and .07 < crush < .16 and nose(after)["work"] > 100,
          "missing permanent physical shortening")
    check(abs(nose(after)["work"] - nose(baseline[3])["work"]) < .1 and
          after["sections"][0]["position"]["z"] - after["buffer"]["z"] > 2,
          "did not retain set after separating from the buffer")
    check(sorted((x["group"], x["cause"]) for x in events) == [("bottom","force"),("top","force")],
          "cover mounts did not release once each by physical force")
    check(not baseline[4]["lifted"] and all(m["released"] for m in baseline[4]["mounts"]) and
          after["lifted"] and after["coverMin"]["x"] > after["sections"][0]["position"]["x"] + .7,
          "released service cover failed independent motion")

    # Save at frame 102, restore at frame 6. Compare all subsequent keyed observations.
    reference = baseline[4:]
    restored, replayed = run(args, "cold", args.project, [t-96 for t in frames[4:]], [
        "CONTROL key:L 1 6 7", "WAIT_SERVICES save 30000 6", "CONTROL key:P 1 21 23"], 99)
    check(not replayed, "old mount failures replayed after cold load")
    hull_error = cover_error = 0.
    for left, right in zip(reference, restored):
        check(left["firstContact"] == right["firstContact"] and left["lifted"] == right["lifted"] and
              all(m["released"] for m in right["mounts"]), "cold mount or scenario state changed")
        for a, b in zip(left["seams"], right["seams"]):
            check(a["key"] == b["key"] and abs(a["work"] - b["work"]) < .1 and
                  distance(a["translation"], b["translation"]) < .001 and
                  distance(a["rotation"], b["rotation"]) < .001, "cold plastic rest state changed")
        for a, b in zip(left["sections"], right["sections"]):
            check(a["key"] == b["key"], "cold part identity changed")
            hull_error = max(hull_error, distance(a["position"],b["position"]))
        cover_error = max(cover_error, distance(left["coverMin"], right["coverMin"]),
                          distance(left["coverMax"], right["coverMax"]))
    check(hull_error < .06 and cover_error < .10, f"cold trajectory error {hull_error}, {cover_error}")
    result = dict(api=args.api, height=args.height, closure_m=shortening, permanent_set_m=crush,
                  nose_plastic_work_J=nose(after)["work"], hardware_failures=events, cover_min_x_m=after["coverMin"]["x"],
                  max_cold_section_error_m=hull_error, max_cold_cover_bounds_error_m=cover_error)

    if args.controls:
        result.update(verify_controls(args, dispatch, lift))
    return result


def cook_hull(baker, source, temp):
    base = temp / "partition.judasdeform"
    hull = temp / "connected.judasdeform"
    subprocess.run([baker, "partition", base, source], check=True)
    subprocess.run([baker, "connected-hull", hull, base, "nose-web", "rear-web", "cab-sill"], check=True)
    return hull


def verify_controls(args, dispatch, lift):
    result = {}
    for case in ("clear_lane", "retained_mounts", "high_yield_nose"):
        with tempfile.TemporaryDirectory(dir=args.output) as tmp:
            temp = Path(tmp)
            folder = temp / "project"
            shutil.copytree(args.project.parent, folder)
            scene = folder / "Scenes/bay.judas"
            if case == "high_yield_nose":
                source = folder / "Authoring/tug.source"
                baked = folder / "Assets/Materials/frame.judasdeform"
                check(cook_hull(args.baker, source, temp).read_bytes() == baked.read_bytes(),
                      "shipped hull differs from source cook")
                cover = temp / "cover.judasdeform"
                mesh = folder / "Assets/Models/service-cover.obj"
                subprocess.run([args.baker, "panel", cover, mesh, "5", "4", "1",
                                "d98a53f4dafa5b279aeb077c90187a7c"], check=True)
                check(cover.read_bytes() == (folder / "Assets/Materials/cover.judasdeform").read_bytes(),
                      "shipped cover differs from source cook")
                rows = source.read_text().splitlines()
                for i, row in enumerate(rows):
                    if row.startswith('material "nose-web" '):
                        fields = row.split()
                        fields[6:8] = ["2500000", "1000000"]  # Yield only. Preserve elastic stiffness.
                        rows[i] = " ".join(fields)
                source.write_text("\n".join(rows) + "\n")
                shutil.copy(cook_hull(args.baker, source, temp), baked)
            else:
                text = scene.read_text()
                if case == "clear_lane":
                    old, new, count = "position 0 0.33 -2.45", "position 3 0.33 -2.45", 1
                else:
                    old, new, count = "380 0", "100000 0", 2
                check(text.count(old) == count, "unexpected authored control")
                scene.write_text(text.replace(old, new))
            samples, events = run(args, case, folder / args.project.name, [55, 101, 154], [dispatch, lift], 160)
            first, last = samples[0], samples[-1]
            work = nose(last)["work"]
            retained = sum(m["active"] and not m["released"] for m in last["mounts"])
            check(last["dispatched"], "buffer control did not run")
            if case != "high_yield_nose":
                check(not events and not last["lifted"] and retained == 2, "control lost a cover mount")
            if case == "clear_lane":
                check(not last["firstContact"] and work < .1, "clear lane caused damage")
            elif case == "retained_mounts":
                check(last["firstContact"] and work > 100, "strong mounts suppressed hull response")
            else:
                check(last["firstContact"] and work < .1 and abs(geometry(last) - geometry(first)) < .012,
                      "elastic control retained a shortened nose")
            result[case] = dict(nose_work_J=work, retained_mounts=retained,
                                closure_m=geometry(first) - geometry(last))
    return result


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("player",type=Path)
    p.add_argument("output",type=Path)
    p.add_argument("--project",type=Path,help="omit to run a relocated native export")
    p.add_argument("--controls", action="store_true", help="recook the assets and run three matched source controls")
    p.add_argument("--baker", type=Path, help="defaults to judas_deformable_bake beside the player")
    p.add_argument("--api",choices=["opengl","vulkan"],default="opengl")
    p.add_argument("--height",choices=[720,1080],type=int,default=720)
    args=p.parse_args()
    if args.controls and not args.project:
        p.error("--controls requires the source project")
    args.player=args.player.resolve()
    args.baker = args.baker.resolve() if args.baker else args.player.with_name("judas_deformable_bake")
    args.project=args.project.resolve() if args.project else None
    args.output=args.output.resolve()
    args.output.mkdir(parents=True,exist_ok=False)
    result=verify(args)
    (args.output/"summary.json").write_text(json.dumps(result,indent=2)+"\n")
    print(json.dumps(result))
