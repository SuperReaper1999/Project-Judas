"""Compare Threshold Test 00 across fresh Linux native and source host processes.

Run under the storage guard with a desktop authoring build. The project lives
outside this repository. Only disposable copies and isolated user data run.
A failed load never counts as parity, even when every player fails alike.
"""
import argparse
from copy import copy
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory

from compiled_matrix import REPO, digest
from compiled_replay import compare_trial, launch, replay
from player_trace import require, rows

ROUTE = REPO / "tests/ThresholdTraversal.txt"
MODES = ("native", "source")
CHECKPOINT = 410  # Looking at the calibration cube after the portal, before Use.
SLOT = "test-threshold"
CUBE = slice(31, 37)  # obj2 position and velocity in the Test 00 harness trace.


def routes(folder):
    lines = ROUTE.read_text().splitlines()
    require(lines[:3] == ["FRAMES 960", "FRAME_SECONDS 0.016666667", "ENTITY 11"],
            "review the changed Threshold route before splitting it")
    before = [f"FRAMES {CHECKPOINT + 1}", *lines[1:3]]
    load = [*lines[1:3], f"LOAD_SLOT {SLOT} 0", "WAIT_SERVICES save 30000 0",
            "SCREENSHOT 1 @OUTPUT@/restored.png", "SCREENSHOT 20 @OUTPUT@/pickup.png"]
    after = [f"FRAMES {960 - CHECKPOINT}", *load]
    indices = {"AXIS": (3, 4), "ACTION": (3, 4), "LOOK": (3,), "SCREENSHOT": (1,)}
    for command in lines[3:]:
        tokens = command.split()
        fields = indices[tokens[0]]
        if int(tokens[fields[0]]) <= CHECKPOINT:
            require(int(tokens[fields[-1]]) <= CHECKPOINT, "input spans checkpoint")
            before.append(command)
        else:
            for index in fields:
                tokens[index] = str(int(tokens[index]) - CHECKPOINT)
            after.append(" ".join(tokens))
    before.extend([f"SAVE_SLOT {SLOT} {CHECKPOINT}", f"WAIT_SERVICES save 30000 {CHECKPOINT}"])
    require("ACTION use 1 10 12" in after and "LOOK 0 -252 22" in after, "unexpected first action")
    # Stop before the next look input. A stationary cube must not lift by itself.
    idle = ["FRAMES 21", *load]
    paths = []
    for name, commands in (("write", before), ("resume", after), ("idle", idle)):
        path = folder / (name + ".txt")
        path.write_text("\n".join(commands) + "\n")
        paths.append(path)
    return paths


def observation(line, boundary_frame=False):
    # The harness restarts its frame/time columns after launch. LastFixedSteps
    # reports the last zero-clock wait frame, checked separately at each boundary.
    fields = line.split(",")
    return fields[2:16] + fields[18 if boundary_frame else 17:]


def boundary(path, frame, samples):
    match = re.search(r"^\[TestHarness\] service save ready after (\d+) wait frames at frame "
                      + str(frame) + "$", path.read_text(), re.M)
    require(match, f"missing save service boundary at {frame}")
    waits = int(match[1])
    require(samples[frame].split(",")[17] == ("0" if waits else "1"), "unexpected boundary steps")
    return waits


def run(args):
    evidence = args.evidence
    require(not any(p.is_relative_to(args.project.parent) for p in (args.scratch, evidence)),
            "scratch and evidence must be outside the game project")
    evidence.mkdir(parents=True)
    write, resume, idle = routes(evidence)
    args.route = ROUTE
    args.graphics, args.size = "opengl", "1024x768"
    args.launcher = args.timing_from = args.profile_depth = None
    with TemporaryDirectory(dir=args.scratch, prefix="threshold-") as temp:
        work = Path(temp)
        shutil.copytree(args.project.parent, work / "project",
                        ignore=shutil.ignore_patterns("Saves", ".cache"))
        args.project = work / "project" / args.project.name
        direct = {mode: replay(mode, work, args, 0) for mode in MODES}
        compare_trial(evidence, 0, direct["native"], direct["source"])
        subprocess.run([sys.executable, ROUTE.with_suffix(".py"),
                        *(evidence / mode / "run.log" for mode in MODES)], check=True)
        reference = direct["native"]["samples"]
        # Guard the observer as well as the input. Test 00 has two sliding
        # panels, the calibration cube and a pressure pad, in that order.
        cube = reference[CHECKPOINT].split(",")[CUBE]
        require(len(cube) == 6 and abs(float(cube[1]) - .32) < .001 and
                reference[419].split(",")[CUBE] == cube and
                float(reference[420].split(",")[CUBE][1]) > float(cube[1]) and
                float(reference[430].split(",")[CUBE][1]) > .7 and
                float(reference[550].split(",")[CUBE][1]) > 1.4, "expected cube pickup and carry")
        opened = reference[670].split(",")
        require(float(opened[38]) < .18 and float(opened[21]) > 1.8 and float(opened[27]) < -1.8,
                "expected depressed pad and open doors")
        report = {"route": digest(ROUTE), "checkpoint": CHECKPOINT, "writes": {}, "loads": {}}
        slots = {}

        def invoke(mode, folder, route):
            trial = copy(args)
            trial.route = route
            return launch(mode, work / mode / "Impact", folder, trial)

        for mode in MODES:
            folder = evidence / ("write-" + mode)
            folder.mkdir()
            result = invoke(mode, folder, write)
            waits = boundary(folder / "run.log", CHECKPOINT, result["samples"])
            for i, sample in enumerate(result["samples"]):
                require(observation(sample, i == CHECKPOINT) == observation(reference[i], i == CHECKPOINT),
                        f"{mode} checkpoint telemetry diverged at frame {i}")
            require(result["screenshots"]["aim.png"] == direct[mode]["screenshots"]["aim.png"],
                    f"{mode} checkpoint view")
            files = list((folder / "user").rglob(SLOT + ".save"))
            require(len(files) == 1, f"{mode} expected a fresh slot")
            slots[mode] = files[0].relative_to(folder)
            report["writes"][mode] = {"sha256": digest(files[0]), "waitFrames": waits}
        require(slots["native"] == slots["source"], "different project storage identities")

        def restart(source, target, control=False):
            label = ("idle-" + source) if control else (source + "-to-" + target)
            folder = evidence / label
            folder.mkdir()
            original = evidence / ("write-" + source) / slots[source]
            slot = folder / slots[target]
            slot.parent.mkdir(parents=True)
            shutil.copyfile(original, slot)
            expected = report["writes"][source]["sha256"]
            require(digest(slot) == expected, "save copy changed")
            entry = report["loads"][label] = {"passed": False, "slot": expected}
            try:
                result = invoke(target, folder, idle if control else resume)
                samples = result["samples"]
                entry["waitFrames"] = boundary(folder / "run.log", 0, samples)
                require(observation(samples[0], True) == observation(reference[CHECKPOINT], True),
                        "loaded world differs at the checkpoint")
                if control:
                    require(all(s.split(",")[CUBE] == cube for s in samples), "cube moved without Use")
                else:
                    require(result["messages"] == direct[target]["messages"], "chamber advance differs")
                    for i, sample in enumerate(samples[1:], 1):
                        require(observation(sample) == observation(reference[CHECKPOINT + i]),
                                f"player or object divergence at resumed frame {i}")
                    for name in ("carry.png", "pad.png", "door.png", "next.png"):
                        require(result["screenshots"][name] == direct[target]["screenshots"][name],
                                f"{name} differs from uninterrupted play")
                entry["passed"] = True
            except (RuntimeError, subprocess.SubprocessError) as exc:
                # Preserve the first fault and attempt the other combinations.
                entry["error"] = str(exc)
                trace = folder / "run.trace"
                if trace.exists():
                    entry["diagnostics"] = [line for line in trace.read_text().splitlines()
                                            if line.startswith(("script asset=", "[TestHarness]"))]
            log = folder / "run.log"
            observed = rows(log) if log.exists() else []
            entry["samples"] = len(observed)
            entry["loadCompleted"] = bool(log.exists() and
                                          re.search(r"service save ready after \d+ wait frames at frame 0$",
                                                    log.read_text(), re.M))
            entry["checkpointMatched"] = bool(entry["loadCompleted"] and observed and
                                              observation(observed[0], True) == observation(reference[CHECKPOINT], True))
            require(digest(slot) == digest(original) == expected, "reader changed the slot")
            (evidence / "summary.json").write_text(json.dumps(report, indent=2) + "\n")
            print("PASS" if entry["passed"] else "FAIL", label, entry.get("error", ""), flush=True)

        for mode in MODES:
            restart(mode, mode)
        restart("native", "source")
        restart("source", "native")
        for mode in MODES:
            if report["loads"][mode + "-to-" + mode]["passed"]:
                restart(mode, mode, control=True)
        failed = [name for name, item in report["loads"].items() if not item["passed"]]
        require(not failed, f"failed {failed}, see {evidence / 'summary.json'}")
        print("PASS own and exchanged slots, pickup, plate, lift, Test 01 and no-Use controls")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for argument in ("build", "project", "scratch", "evidence"):
        parser.add_argument(argument, type=lambda s: Path(s).resolve())
    try:
        run(parser.parse_args())
    except RuntimeError as error:
        parser.exit(1, f"{error}\n")
