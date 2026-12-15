"""Compare a standalone compiled export with the source-compiling desktop host."""
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def same(left, right):
    # Python equality alone accepts false for zero and true for one.
    return json.dumps(left, sort_keys=True) == json.dumps(right, sort_keys=True)


def rows(path):
    text = path.read_text()
    samples = [line for line in text.splitlines() if line.split(",")[0].isdigit()]
    # The terrain comparison predates its publication barriers. Compare the
    # measured simulation count on those frames, and separately check that
    # no fixed step was run by the final zero-clock wait.
    counts = dict(re.findall(r"^\[TestHarness\] before terrain wait at frame (\d+) fixed steps (\d+)$", text, re.M))
    for waits, frame in re.findall(r"^\[TestHarness\] service terrain ready after (\d+) wait frames at frame (\d+)$",
                                   text, re.M):
        index = int(frame)
        data = samples[index].split(",")
        require(data[0] == frame and data[17] == ("0" if int(waits) else counts[frame]),
                f"unexpected fixed steps during terrain publication at {frame}")
        data[17] = counts[frame]
        samples[index] = ",".join(data)
    return samples


def samples(path):
    return [json.loads(line.removeprefix("JudasJSSample ")) for line in path.read_text().splitlines()
            if line.startswith("JudasJSSample ")]


def stage_player(build, mode, project, package, log=None, env=None):
    """Use the real exporter for both content trees. Only the host needs authoring tools."""
    require(mode in ("native", "source"), f"unknown player {mode}")
    exporter = build / "judas_export"
    executable = package / "judas"
    options = dict(check=True, timeout=1500, stdout=log, stderr=subprocess.STDOUT, env=env)
    if mode == "native":
        subprocess.run([exporter, project, package], **options)
        subprocess.run([sys.executable, Path(__file__).with_name("audit_link.py"), "--desktop",
                        build, executable], **options)
    else:
        # This is a disposable authoring test, never a distributable package.
        # The source player compiles on load, like Editor Play. Keep the same
        # startup marker, scripts and save identity as the standalone export.
        subprocess.run([exporter, "--stage-content", project, package, build / "judas"], **options)
        shutil.copy2(build / "judas", executable)
        (package / "share").symlink_to((build / "share").resolve(), target_is_directory=True)


def run_trace(launcher, root, reference_root, name, entity, count, commands):
    route = root / (name + ".txt")
    log = root / (name + ".log")
    route.write_text(f"FRAMES {count}\nFRAME_SECONDS 0.016666667\nENTITY {entity}\n" + commands)
    env = dict(os.environ, XDG_DATA_HOME=str(root / "user"), JUDAS_TEST_SCRIPT=str(route),
               JUDAS_WINDOW_SIZE="1280x720", JUDAS_METADATA_TRACE="1")
    env["JUDAS_TRACE_FIXED"] = "1"
    if "JUDAS_TRACE_BINDINGS" in env:
        player = launcher.parent / "Impact/judas"
        (root / (name + ".sha256")).write_text(hashlib.sha256(player.read_bytes()).hexdigest() + "\n")
    with log.open("w") as out, (root / (name + ".trace")).open("w") as err:
        subprocess.run([launcher], cwd=launcher.parent, env=env, stdout=out, stderr=err, timeout=90, check=True)
    result = rows(log)
    require(len(result) == count, f"{name}: expected {count} frames")
    contexts = re.search(r"JSON-contexts=(\d+)", log.read_text())
    require(contexts and int(contexts[1]) == 0, f"{name}: unexpected metadata runtime")
    if reference_root:
        reference = rows(reference_root / log.name)
        require(len(reference) == count, "reference length mismatch")
        for i, (actual, expected) in enumerate(zip(result, reference)):
            require(actual == expected, f"{name} frame {i}: {actual} vs {expected}")
    return [tuple(map(float, line.split(",")[2:14])) for line in result]


if __name__ == "__main__":
    # The generated body-command campaign uses the same two staging paths.
    build, project, root = map(Path, sys.argv[1:])
    for mode in ("native", "source"):
        stage_player(build, mode, project, root / mode / "Impact")
