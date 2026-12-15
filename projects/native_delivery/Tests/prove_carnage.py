"""Compare the Carnage tank checkpoint in native and source host desktop exports.

Use an ordinary migration build, the private Impact.judasproj and PlayVulkan.sh.
The route runs untouched first. Every save and restart gets a new user directory.
"""
import argparse
from copy import copy
import json
import math
from pathlib import Path
import re
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory

from compiled_matrix import REPO, digest
from compiled_replay import compare_trial, launch, replay
from player_trace import require, rows

ROUTE = REPO / "tests/CarnageDrive.txt"
INSPECT = REPO / "scripts/android/inspect_save.py"
SCENE = "Scenes/ImpactTank.judas"
MODES = ("native", "source")
SLOT = "test-carnage-tank"
CHECKPOINTS = (165, 190, 235, 337)
RELEASE = 210
VIEWS = (165, 209, RELEASE, 235, 259, 350, 440)


def progress_frame(cut):
    # Before the collapse, measure uncontested motion up to the release.
    # Afterwards allow the same 40 ticks in both powered and coasting runs.
    return RELEASE - cut - 1 if cut < RELEASE else 40


def routes(folder, cut):
    """Cut a held axis across a zero-clock load boundary without replaying the garage."""
    require(cut in CHECKPOINTS, "unqualified checkpoint")
    lines = ROUTE.read_text().splitlines()
    require(lines[:2] == ["FRAMES 450", "FRAME_SECONDS 0.016666667"]
            and lines[6:9] == ["AXIS vehicle_throttle 1 100 420", "ACTION shot 1 210 218",
                              "EXPECT_VIEWPORT 1920 1080 448"]
            and lines[9:-1] == [f"SCREENSHOT {i} @OUTPUT@/{i}.png" for i in VIEWS]
            and lines[-1] == "PRESENT_ALL",
            "review the changed drive before splitting it")
    checkpoint_view = f"SCREENSHOT {cut} @OUTPUT@/{cut}.png"
    direct = ROUTE
    if checkpoint_view not in lines:
        # Preserve all seven original captures and add the later boundary.
        direct = folder / "drive.txt"
        index = 9 + sum(f < cut for f in VIEWS)
        direct.write_text("\n".join([*lines[:index], checkpoint_view, *lines[index:]]) + "\n")
    before = [f"FRAMES {cut + 1}", *lines[1:6], f"AXIS vehicle_throttle 1 100 {cut + 1}",
              *([lines[7]] if cut > RELEASE else []),
              f"SAVE_SLOT {SLOT} {cut}", f"WAIT_SERVICES save 30000 {cut}",
              f"EXPECT_SCENE {SCENE} {cut}", "PRESENT_ALL", checkpoint_view]
    # EXPECT_SCENE executes before WAIT_SERVICES on the same frame.
    load = [lines[1], f"LOAD_SLOT {SLOT} 0", "WAIT_SERVICES save 30000 0",
            f"EXPECT_SCENE {SCENE} 1", "EXPECT_VIEWPORT 1920 1080 1"]
    after = [f"FRAMES {450 - cut}", *load, f"AXIS vehicle_throttle 1 1 {420 - cut}",
             *([f"ACTION shot 1 {RELEASE - cut} {218 - cut}"] if cut < RELEASE else []),
             f"EXPECT_VIEWPORT 1920 1080 {448 - cut}"]
    for command in lines[9:-1]:
        op, when, path = command.split()
        if int(when) <= cut:
            continue
        after.append(f"{op} {int(when) - cut} {path}")
    after.append("PRESENT_ALL")
    coast_frames = 236 - cut if cut < RELEASE else progress_frame(cut) + 6
    coast = [f"FRAMES {coast_frames}", *load, "PRESENT_ALL"]
    result = [direct]
    for name, commands in (("write", before), ("resume", after), ("coast", coast)):
        path = folder / (name + ".txt")
        path.write_text("\n".join(commands) + "\n")
        result.append(path)
    return result


def bodies(line):
    fields = line.split(",")[19:]
    require(len(fields) >= 42 and len(fields) % 6 == 0, "incomplete tank or shutter data")
    return [fields[i:i + 6] for i in range(0, len(fields), 6)]


def observe(line, order, boundary=False):
    # Runtime slots follow scene order. The persisted scene can enumerate the
    # same bodies in a different order. Reorder the checkpoint bodies by ID once.
    # Any later bodies must still appear in the same order on both players.
    fields = line.split(",")
    objects = bodies(line)
    return (fields[2:16], fields[18 if boundary else 17:19],
            [objects[i] for i in order], objects[len(order):])


def timeline(log, offset):
    """The harness prints callback output immediately before the corresponding CSV row."""
    next_frame = offset
    events = []
    for line in log.read_text().splitlines():
        if line.startswith("JS: "):
            events.append((next_frame, line))
        if line.split(",")[0].isdigit():
            next_frame += 1
    return events


def releases(events):
    return [(frame, msg) for frame, msg in events if msg.startswith("JS: RELEASE ")]


def particles(trace, offset):
    captures = {}
    for line in trace.read_text().splitlines():
        if line.startswith("[HarnessPresent] "):
            fields = dict(pair.split("=", 1) for pair in line.split()[1:] if "=" in pair)
            if fields.get("capture") == "1":
                captures[f"{int(fields['frame']) + offset}.png"] = int(fields["particles"])
    return captures


def continuation_messages(direct, restarted, cut):
    # Every process first opens the default scene. Only its original frame-zero
    # startup messages should precede the loaded scene's continuation.
    startup = [(cut, msg) for f, msg in direct if f == 0]
    remaining = [(f, msg) for f, msg in direct if f > cut]
    return restarted == startup + remaining


def service(log, frame, samples):
    waits = re.findall(r"^\[TestHarness\] service save ready after (\d+) wait frames at frame "
                       + str(frame) + "$", log.read_text(), re.M)
    require(len(waits) == 1 and len(samples) > frame, "expected one service boundary")
    steps = samples[frame].split(",")
    require(len(steps) >= 19 and steps[17] == ("0" if int(waits[0]) else "1"), "unexpected boundary steps")
    return int(waits[0])


def checkpoint(slot, authored_ids, released=()):
    saved = json.loads(subprocess.check_output([sys.executable, INSPECT, slot], timeout=30))
    ids = saved["entities"]["dynamicEntityIds"]
    require(saved["scene"] == SCENE and saved["name"] == SLOT and saved["checksumVerified"],
            "bad slot, save or scene")
    # The workshop promotes pool entries in ascending order, then promotes
    # the structural batch in release order. Never fit an order to positions.
    debris = sorted(i for i in ids if 7600 <= int(i) < 7608)
    live = [*authored_ids, *debris, *released]
    require(len(debris) == (4 if released else 0) and len(ids) == len(set(ids)) == len(live)
            and set(ids) == set(live), "unexpected saved bodies")
    if released:
        states = [s["state"] for s in saved["scripts"] if s["entity"] == "1000"]
        require(len(states) == 1 and states[0].get("rubbleTime", 0) > 0 and
                [str(p["id"]) for p in states[0].get("loose", []) if not p["removed"]] == list(released),
                "workshop does not contain the live collapse")
    require(digest(slot) == saved["sha256"], "slot changed during inspection")
    return {"slot": saved["sha256"], "payload": saved["payloadSha256"], "scene": saved["scene"],
            "contactVersion": saved["participants"].get("contacts", {}).get("version"),
            "project": saved["project"], "content": saved["content"],
            "order": [ids.index(entity) for entity in live], "ids": ids, "liveIds": live,
            "scriptStates": len(saved["scripts"])}


def evaluate(samples, pictures, events, reference, order, expected, cut):
    """Report exact continuity separately from agreement between cold starts."""
    uninterrupted = reference["samples"][cut:]
    require(len(samples) == len(uninterrupted), "short continuation")
    changed = []
    errors = []
    for i, (live, cold) in enumerate(zip(uninterrupted, samples)):
        a = observe(live, range(len(order)), i == 0)
        b = observe(cold, order, i == 0)
        if a != b:
            changed.append(i)
        errors.append(math.dist([float(x) for x in a[2][0][:3]], [float(x) for x in b[2][0][:3]]))
    require(set(pictures) == {f"{frame}.png" for frame in VIEWS if frame > cut}, "incomplete visual comparison")
    images = {k: h == reference["screenshots"][k] for k, h in pictures.items()}
    delta = RELEASE - cut
    same_messages = continuation_messages(expected, events, cut)
    same_releases = releases(events) == [(f, msg) for f, msg in releases(expected) if f > cut]
    same_simulation = not changed and same_messages and same_releases
    return {"releaseMatches": same_releases, "releases": releases(events), "messageMatches": same_messages,
            "moving": float(bodies(samples[progress_frame(cut)])[order[0]][2]) <
                      float(bodies(samples[0])[order[0]][2]) - 1,
            "bodyCountsMatch": all(len(bodies(a)) == len(bodies(b)) for a, b in zip(uninterrupted, samples)),
            "changedSamples": len(changed), "firstChange": changed[0] if changed else None,
            "tankErrorMetres": {"atRelease": errors[delta] if delta > 0 else None, "max": max(errors), "final": errors[-1]},
            "matchingImages": images, "exactSimulation": same_simulation,
            "exact": same_simulation and all(images.values())}


def run(args):
    out = args.evidence
    require(not any(p.is_relative_to(args.project.parent) for p in (args.scratch, out)),
            "keep scratch and evidence outside the project")
    out.mkdir(parents=True)
    args.route, write, resume, coast = routes(out, args.checkpoint)
    args.graphics, args.size = "vulkan", "1920x1080"
    args.timing_from = args.profile_depth = None
    with TemporaryDirectory(dir=args.scratch, prefix="carnage-checkpoint-") as temp:
        compare(args, Path(temp), write, resume, coast)


def compare(args, work, write, resume, coast):
    out, cut = args.evidence, args.checkpoint
    shutil.copytree(args.project.parent, work / "project", ignore=shutil.ignore_patterns("Saves", ".cache"))
    args.project = work / "project" / args.project.name
    scene = (args.project.parent / SCENE).read_text()
    ids = [key for key, text in re.findall(r"^object (\d+) [^\n]*\n(.*?)^end$", scene, re.M | re.S)
           if re.search(r"^[ \t]+body dynamic ", text, re.M)]
    require(len(ids) == 7 and ids[0] == "4003", "expected the tank and six shutter segments")
    direct = {mode: replay(mode, work, args, 0) for mode in MODES}
    compare_trial(out, 0, direct["native"], direct["source"])
    builds = {}
    build = json.loads((out / "native/BUILD_PROVENANCE.json").read_text())
    require(build["runtime_sha256"] == digest(work / "native/Impact/judas"), "exported player changed")
    require(build["runtime"]["build_id"] == build["exporter"]["build_id"], "export build mismatch")
    builds["native"] = build["runtime"]
    builds["source"] = json.loads((out / "source/SOURCE_BUILD_INFO.json").read_text())
    require(builds["native"]["build_id"] == builds["source"]["build_id"], "different player revisions")
    reference = direct["native"]
    live = reference["samples"]
    expected = timeline(out / "native/run.log", 0)
    require(expected == timeline(out / "source/run.log", 0), "uninterrupted callback timing differs")
    collapse = releases(expected)
    require(len(collapse) == 15 and len({msg.split()[2] for _, msg in collapse}) == 15
            and all(frame == RELEASE for frame, _ in collapse)
            and len(bodies(live[RELEASE - 1])) == 7 and len(bodies(live[RELEASE])) == 26
            and float(bodies(live[cut])[0][5]) < -1, "expected a moving tank and the first collapse")
    released = [msg.split()[2] for f, msg in collapse if f <= cut]
    moving_debris = sum(math.hypot(*map(float, body[3:])) > .03 for body in bodies(live[cut])[7:])
    require(not released or moving_debris, "post-collapse checkpoint must include moving debris")
    report = {"route": digest(args.route), "cut": cut, "liveIds": ids, "build": builds["native"]["build_id"],
              "movingDebris": moving_debris,
              "particles": particles(out / "native/run.trace", 0),
              "writes": {}, "loads": {}}

    def save_report():
        (out / "summary.json").write_text(json.dumps(report, indent=2) + "\n")

    def invoke(mode, folder, route):
        trial = copy(args)
        trial.route = route
        return launch(mode, work / mode / "Impact", folder, trial)

    slots = {}
    for mode in MODES:
        folder = out / ("write-" + mode)
        folder.mkdir()
        result = invoke(mode, folder, write)
        samples = result["samples"]
        wait = service(folder / "run.log", cut, samples)
        require(samples[:-1] == live[:cut] and
                observe(samples[cut], range(7), True) == observe(live[cut], range(7), True),
                f"{mode} checkpoint differs from uninterrupted drive")
        require(result["screenshots"][f"{cut}.png"] == reference["screenshots"][f"{cut}.png"],
                f"{mode} checkpoint view differs")
        matches = list((folder / "user").rglob(SLOT + ".save"))
        require(len(matches) == 1 and matches[0].resolve().is_relative_to(folder / "user"),
                f"{mode} expected one isolated save")
        slots[mode] = matches[0].relative_to(folder)
        report["writes"][mode] = {**checkpoint(matches[0], ids, released), "waitFrames": wait}
        report["liveIds"] = report["writes"][mode]["liveIds"]
        save_report()
    require(slots["native"] == slots["source"] and all(
        report["writes"]["native"][k] == report["writes"]["source"][k] for k in ("project", "content")),
        "different project or save content identities")
    report["equalPayloads"] = report["writes"]["native"]["payload"] == report["writes"]["source"]["payload"]
    active, coasting = {}, {}

    def restart(source, target, control=False):
        label = "coast-" + source if control else source + "-to-" + target
        folder = out / label
        original = out / ("write-" + source) / slots[source]
        slot = folder / slots[target]
        slot.parent.mkdir(parents=True)
        shutil.copyfile(original, slot)
        info = report["writes"][source]
        require(digest(slot) == info["slot"], "copy changed")
        entry = report["loads"][label] = {"slot": info["slot"], "completed": False}
        order = info["order"]
        log = folder / "run.log"
        try:
            result = invoke(target, folder, coast if control else resume)
            samples = result["samples"]
            events = timeline(log, cut)
            result["timeline"] = events
            if control:
                stop = progress_frame(cut)
                powered = active[source + "-to-" + source]["samples"]
                require(not releases(events) and all(len(bodies(r)) == len(order) for r in samples),
                        "unexpected release or body count in coasting control")
                advance = float(bodies(samples[stop])[order[0]][2]) - float(bodies(powered[stop])[order[0]][2])
                entry["poweredAdvanceMetres"] = advance
                require(advance > 0, "throttle made no forward progress")
                coasting[source] = result
            else:
                entry.update(evaluate(samples, result["screenshots"], events, reference, order, expected, cut))
                entry["particles"] = particles(folder / "run.trace", cut)
                active[label] = result
            entry["completed"] = True
        except (RuntimeError, subprocess.SubprocessError) as exc:
            entry["failure"] = str(exc)
            trace = folder / "run.trace"
            if trace.exists():
                entry["diagnostics"] = [s for s in trace.read_text(errors="replace").splitlines()
                                        if "script asset=" in s or "[TestHarness]" in s][:5]
        finally:
            samples = rows(log) if log.exists() else []
            entry["frames"] = len(samples)
            entry["slotIntact"] = slot.is_file() and digest(slot) == digest(original) == info["slot"]
            entry["boundary"] = False
            if samples:
                try:
                    entry["waitFrames"] = service(log, 0, samples)
                    entry["boundary"] = observe(samples[0], order, True) == observe(live[cut], range(len(order)), True)
                except RuntimeError as exc:
                    entry["boundaryError"] = str(exc)
            save_report()
            print(label, "boundary", entry["boundary"], "frames", len(samples), flush=True)

    for source, target in (("native", "native"), ("source", "source"),
                           ("native", "source"), ("source", "native")):
        restart(source, target)
    if len(active) == 4:
        for mode in MODES:
            restart(mode, mode, True)
    report["sameRestarts"] = len(active) == 4 and all(x == active["native-to-native"] for x in active.values())
    report["sameCoasting"] = len(coasting) == 2 and coasting["native"] == coasting["source"]
    report["gameplay"] = report["sameRestarts"] and report["sameCoasting"] and all(
        item["completed"] and item["boundary"] and item["slotIntact"]
        and (name.startswith("coast-") or (item["releaseMatches"] and item["moving"]
                                           and item["bodyCountsMatch"]))
        for name, item in report["loads"].items())
    report["exactSimulation"] = report["gameplay"] and all(report["loads"][k]["exactSimulation"] for k in active)
    report["exactContinuation"] = report["gameplay"] and all(report["loads"][k]["exact"] for k in active)
    save_report()
    require(report["equalPayloads"] and report["gameplay"], f"checkpoint failed, see {out / 'summary.json'}")
    print("PASS own and exchanged gameplay, release order, coasting controls and restart agreement")
    require(report["exactContinuation"], f"cold and uninterrupted drives differ, see {out / 'summary.json'}")
    print("PASS uninterrupted telemetry, callback messages and captures")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("build", "project", "launcher", "scratch", "evidence"):
        parser.add_argument(name, type=lambda s: Path(s).resolve())
    parser.add_argument("--checkpoint", type=int, choices=CHECKPOINTS, default=CHECKPOINTS[0],
                        help="Save before or after the first collapse (default: %(default)s)")
    try:
        options = parser.parse_args()
        run(options)
    except subprocess.SubprocessError as error:
        parser.exit(1, f"{error}\nSee the build and player logs in {options.evidence}\n")
    except RuntimeError as error:
        parser.exit(1, f"{error}\n")
