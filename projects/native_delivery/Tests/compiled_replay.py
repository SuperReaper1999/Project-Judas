"""Compare the same fixed-frame harness route in two disposable desktop exports.

The input can contain @OUTPUT@ in SCREENSHOT paths. Use an absolute launcher
path only for games whose launcher starts ./Impact/judas from its directory.
"""
from argparse import ArgumentParser
from pathlib import Path
from tempfile import TemporaryDirectory
import json
import math
import os
import re
import shutil
import subprocess
import sys

from compiled_matrix import HERE, REPO, digest
from player_trace import require, rows


def trial_directory(args, mode, trial):
    return args.evidence / (mode if trial == 0 else f"{mode}-{trial + 1}")


def replay(mode, work, args, trial):
    package = work / mode / "Impact"
    package.parent.mkdir(exist_ok=trial > 0)
    output = trial_directory(args, mode, trial)
    output.mkdir()
    if trial == 0:
        export(mode, package, output, args)
    return launch(mode, package, output, args)


def export(mode, package, output, args):
    strict = mode == "native"
    command = [args.build / "judas_export"]
    if not strict:
        command.append("--mixed")
    with (output / "build.log").open("w") as log:
        subprocess.run(command + [args.project, package], check=True, cwd=REPO, timeout=1500,
                       stdout=log, stderr=subprocess.STDOUT)
        if strict:
            subprocess.run([sys.executable, HERE / "audit_link.py", "--desktop", args.build, package / "judas"],
                           check=True, timeout=180, stdout=log, stderr=subprocess.STDOUT)


def launch(mode, package, output, args):
    strict = mode == "native"
    route = output / "input.txt"
    route.write_text(args.route.read_text().replace("@OUTPUT@", str(output)))
    count = re.search(r"^FRAMES (\d+)\s*$", route.read_text(), re.M)
    require(count, "a fixed FRAMES route is required")
    launcher = package / "judas"
    if args.launcher:
        launcher = package.parent / args.launcher.name
        shutil.copy2(args.launcher, launcher)
    environment = dict(os.environ, JUDAS_GRAPHICS=args.graphics, JUDAS_WINDOW_SIZE=args.size,
                       JUDAS_TEST_SCRIPT=str(route), JUDAS_METADATA_TRACE="1",
                       XDG_CONFIG_HOME=str(output / "config"), XDG_DATA_HOME=str(output / "user"))
    for key in ("JUDAS_NATIVE_ONLY", "JUDAS_FORBID_QUICKJS", "JUDAS_DISABLE_FIXED", "JUDAS_TRACE_FIXED",
                "JUDAS_ENGINE_ROOT", "JUDAS_HITCH_OUTPUT", "JUDAS_PROFILE", "JUDAS_PROFILE_OUTPUT",
                "JUDAS_PROFILE_DEPTH", "JUDAS_PROFILE_SCRIPTS", "JUDAS_PROFILE_RENDER_DETAIL"):
        environment.pop(key, None)
    if args.profile_depth is not None:
        environment.update(JUDAS_PROFILE="1", JUDAS_PROFILE_OUTPUT=str(output / "profile.json"),
                           JUDAS_PROFILE_DEPTH=str(args.profile_depth), JUDAS_PROFILE_SCRIPTS="0")
    if strict:
        environment.update(JUDAS_NATIVE_ONLY="1", JUDAS_FORBID_QUICKJS="1")
    else:
        environment["JUDAS_DISABLE_FIXED"] = "1"
    files = [package / "judas", *sorted(package.rglob("*.js"))]
    identity = {"input": digest(args.route), "project": digest(args.project), "launcher": digest(launcher),
                "package": {str(p.relative_to(package)): digest(p) for p in files}}
    (output / "identity.json").write_text(json.dumps(identity, indent=2)+"\n")
    shutil.copy2(package / "BUILD_PROVENANCE.json", output)
    log = output / "run.log"
    diagnostic = output / "run.trace"
    execute = [launcher]
    if args.timing_from is not None:
        execute = ["/usr/bin/time", "-f", "%M", "-o", output / "peak-rss-kib.txt", launcher]
    with log.open("w") as out, diagnostic.open("w") as err:
        subprocess.run(execute, cwd=launcher.parent, env=environment, stdout=out, stderr=err,
                       check=True, timeout=600)
    require("script asset=" not in diagnostic.read_text(), f"{mode} scripting fault")
    text = log.read_text()
    contexts = re.search(r"JSON-contexts=(\d+)", text)
    require(contexts and (int(contexts[1]) == 0) == strict, f"unexpected {mode} metadata path")
    samples = rows(log)
    require(len(samples) == int(count[1]), f"{mode} logged {len(samples)} of {count[1]} frames")
    require(all(int(line.split(",")[0]) == i for i, line in enumerate(samples)), f"{mode} frame order")
    events = [line for line in text.splitlines() if line.startswith("JS: ")]
    shots = {p.name: digest(p) for p in output.glob("*.png")}
    expected = re.findall(r"^SCREENSHOT \d+ @OUTPUT@/([^/\n]+)$", args.route.read_text(), re.M)
    require(set(expected) == shots.keys(), f"{mode} missing or unexpected captures")
    print(mode, len(samples), "frames,", len(events), "messages,", len(shots), "captures", flush=True)
    if args.timing_from is not None:
        intervals(output, diagnostic, len(samples), args.timing_from)
    elif args.profile_depth is not None:
        profile = json.loads((output / "profile.json").read_text())
        require(profile["capture_enabled"] and profile["frames"], f"{mode} missing profile frames")
        require(profile["limits"]["recorded_scope_depth"] == args.profile_depth, f"{mode} profile depth")
        require(not any(s["name"] == "Script lifecycle callback" or s["name"].startswith("Script asset: ")
                        for frame in profile["frames"] for s in frame["scopes"]),
                f"{mode} per-slot profiling enabled during phase comparison")
        failures = {k: n for k, n in profile["diagnostics"].items() if n}
        require(not failures, f"{mode} incomplete profile {failures}. Try a smaller --profile-depth.")
        print(output.name, "retained", len(profile["frames"]), "profile frames", flush=True)
    return {"samples": samples, "messages": events, "screenshots": shots,
            "scripts": {k: v for k, v in identity["package"].items() if k.endswith(".js")}}


def intervals(output, diagnostic, count, start):
    """Report displayed intervals separately from startup and CPU work."""
    frames = [dict(pair.split("=", 1) for pair in line.split()[1:] if "=" in pair)
              for line in diagnostic.read_text().splitlines() if line.startswith("[HarnessPresent]")]
    require(len(frames) == count, "expected PRESENT_ALL for every frame")
    require(0 < start < count, "--timing-from must exclude frame zero and leave measured frames")
    require(all(int(f["frame"]) == i and f["capture"] == "0" for i, f in enumerate(frames)),
            "non-contiguous frames or synchronous captures in timing route")
    data = [float(f["intervalMs"]) for f in frames]
    require(all(math.isfinite(ms) and ms >= 0 for ms in data), "invalid frame interval")

    def stats(first, last):
        values = sorted(data[first:last])
        if not values:
            return None
        return {
            "count": len(values),
            **{k: values[math.ceil(p * len(values)) - 1] for k, p in
               (("p50_ms", .5), ("p95_ms", .95), ("p99_ms", .99), ("max_ms", 1))},
            "over_16_67_ms": [i for i in range(first, last) if data[i] > 16.67],
            "over_8_33_ms": sum(ms > 8.33 for ms in values),
            "slowest_frames": sorted(range(first, last), key=data.__getitem__, reverse=True)[:5],
        }

    summary = {
        "first_measured": start,
        "peak_rss_kib": int((output / "peak-rss-kib.txt").read_text()),
        "startup": stats(1, start), "measured": stats(start, count),
        "display": sorted(set((f["width"], f["height"], f["interval"]) for f in frames)),
        "discarded": sum(float(f["discarded"]) for f in frames),
        "clipped": sum(float(f["clipped"]) for f in frames),
    }
    (output / "intervals.json").write_text(json.dumps(summary, indent=2)+"\n")
    fields = ("steps", "width", "height", "interval", "visible", "draws", "triangles", "shadows",
              "lights", "particles", "capped", "clipped", "discarded")
    workload = [[f[key] for key in fields] for f in frames]
    (output / "workload.json").write_text(json.dumps({"fields": fields, "frames": workload})+"\n")
    print(output.name, summary["measured"], flush=True)


def compare(args):
    require(args.trials >= 1, "at least one trial is required")
    if args.timing_from is not None:
        route = args.route.read_text().splitlines()
        require("PRESENT_ALL" in route and not any(line.startswith("SCREENSHOT") for line in route),
                "timing requires a PRESENT_ALL route without screenshots")
        require(Path("/usr/bin/time").is_file(), "timing requires GNU time for per-launch peak RSS")
    args.evidence.mkdir(parents=True, exist_ok=False)
    with TemporaryDirectory(dir=args.scratch, prefix="replay-") as tmp:
        reference, identities = None, {}
        for trial in range(args.trials):
            order = ("native", "mixed") if trial % 2 == 0 else ("mixed", "native")
            pair = {}
            for mode in order:
                pair[mode] = replay(mode, Path(tmp), args, trial)
                output = trial_directory(args, mode, trial)
                identity = json.loads((output / "identity.json").read_text())
                require(identity == identities.setdefault(mode, identity), "package or input changed across trials")
                if args.timing_from is not None:
                    pair[mode]["workload"] = json.loads((output / "workload.json").read_text())["frames"]
            if reference is None:
                reference = pair["native"]
            compare_trial(args.evidence, trial, pair["native"], pair["mixed"])
            require(reference == pair["native"], f"trial {trial + 1} differs from the first trial")


def compare_trial(evidence, trial, native, mixed):
    require(native["scripts"] == mixed["scripts"], "player packages contain different scripts")
    differences = {}
    for key in ("samples", "messages", "workload"):
        if key not in native:
            continue
        differences[key] = [i for i, (a, b) in enumerate(zip(native[key], mixed[key])) if a != b]
        differences[key].extend(range(min(len(native[key]), len(mixed[key])), max(len(native[key]), len(mixed[key]))))
    differences["screenshots"] = [p for p, image in native["screenshots"].items() if mixed["screenshots"][p] != image]
    name = "differences.json" if trial == 0 else f"differences-{trial + 1}.json"
    (evidence / name).write_text(json.dumps(differences, indent=2)+"\n")
    for key, mismatches in differences.items():
        require(not mismatches, f"{key} differ at {mismatches[:5]}")
    print("PASS matched scripts and exact " + ", ".join(differences))


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    for name in ("build", "project", "route", "scratch", "evidence"):
        parser.add_argument(name, type=lambda p: Path(p).resolve())
    parser.add_argument("--launcher", type=lambda p: Path(p).resolve(strict=True))
    parser.add_argument("--graphics", choices=("opengl", "vulkan"), default="opengl")
    parser.add_argument("--size", default="1024x768")
    parser.add_argument("--trials", type=int, default=1,
                        help="reuse both packages in alternating launch order, comparing every trial")
    measurement = parser.add_mutually_exclusive_group()
    measurement.add_argument("--timing-from", type=int,
                             help="first measured frame on a screenshot-free PRESENT_ALL route")
    measurement.add_argument("--profile-depth", type=int, choices=range(1, 65), metavar="DEPTH",
                             help="capture a separate engine profile, omitting per-script instrumentation")
    compare(parser.parse_args())
