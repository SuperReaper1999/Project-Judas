"""Compare the same fixed-frame harness route in two disposable desktop exports.

The input can contain @OUTPUT@ in SCREENSHOT paths. Use an absolute launcher
path only for games whose launcher starts ./Impact/judas from its directory.
"""
from argparse import ArgumentParser
from pathlib import Path
from tempfile import TemporaryDirectory
import json
import os
import re
import shutil
import subprocess
import sys

from compiled_matrix import HERE, REPO, digest
from player_trace import require, rows


def replay(mode, work, args):
    strict = mode == "native"
    package = work / mode / "Impact"
    package.parent.mkdir()
    output = args.evidence / mode
    output.mkdir()
    command = [args.build / "judas_export"]
    if not strict:
        command.append("--mixed")
    with (output / "build.log").open("w") as log:
        subprocess.run(command + [args.project, package], check=True, cwd=REPO, timeout=1500,
                       stdout=log, stderr=subprocess.STDOUT)
        if strict:
            subprocess.run([sys.executable, HERE / "audit_link.py", "--desktop", args.build, package / "judas"],
                           check=True, timeout=180, stdout=log, stderr=subprocess.STDOUT)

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
                "JUDAS_ENGINE_ROOT", "JUDAS_PROFILE_OUTPUT"):
        environment.pop(key, None)
    if strict:
        environment.update(JUDAS_NATIVE_ONLY="1", JUDAS_FORBID_QUICKJS="1")
    else:
        environment["JUDAS_DISABLE_FIXED"] = "1"
    files = [route, package / "judas", *sorted(package.rglob("*.js"))]
    identity = {"input": digest(args.route), "project": digest(args.project), "launcher": digest(launcher),
                "package": {str(p.relative_to(package)): digest(p) for p in files[1:]}}
    (output / "identity.json").write_text(json.dumps(identity, indent=2)+"\n")
    shutil.copy2(package / "BUILD_PROVENANCE.json", output)
    log = output / "run.log"
    diagnostic = output / "run.trace"
    with log.open("w") as out, diagnostic.open("w") as err:
        subprocess.run([launcher], cwd=launcher.parent, env=environment, stdout=out, stderr=err,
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
    return {"samples": samples, "messages": events, "screenshots": shots}


def compare(args):
    args.evidence.mkdir(parents=True, exist_ok=False)
    with TemporaryDirectory(dir=args.scratch, prefix="replay-") as tmp:
        native, mixed = (replay(mode, Path(tmp), args) for mode in ("native", "mixed"))
    differences = {}
    for key in ("samples", "messages"):
        differences[key] = [i for i, (a, b) in enumerate(zip(native[key], mixed[key])) if a != b]
        differences[key].extend(range(min(len(native[key]), len(mixed[key])), max(len(native[key]), len(mixed[key]))))
    differences["screenshots"] = [p for p, image in native["screenshots"].items() if mixed["screenshots"][p] != image]
    (args.evidence / "differences.json").write_text(json.dumps(differences, indent=2)+"\n")
    for key, mismatches in differences.items():
        require(not mismatches, f"{key} differ at {mismatches[:5]}")
    print("PASS exact script messages, telemetry and screenshots")


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    for name in ("build", "project", "route", "scratch", "evidence"):
        parser.add_argument(name, type=lambda p: Path(p).resolve())
    parser.add_argument("--launcher", type=lambda p: Path(p).resolve(strict=True))
    parser.add_argument("--graphics", choices=("opengl", "vulkan"), default="opengl")
    parser.add_argument("--size", default="1024x768")
    compare(parser.parse_args())
