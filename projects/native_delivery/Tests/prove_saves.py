"""Exercise the authored save UI through separate launches with isolated user data."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

args = argparse.ArgumentParser(description=__doc__)
args.add_argument("launcher", type=Path)
args.add_argument("output", type=Path)
args.add_argument("--reference", type=Path, help="Compare mixed export to native evidence")
options = args.parse_args()
launcher = options.launcher.resolve(strict=True)
options.output.mkdir(exist_ok=True, parents=True)
root = Path(tempfile.mkdtemp(prefix="save-ui-", dir=options.output.resolve()))
print(root, flush=True)
assets = Path(__file__).resolve().parents[2] / "2d_traversal_workshop" / "Assets"
for source in ("controls.js", "hud.judasui"):
    if (assets / source).read_bytes() != (launcher.parent / "Impact/Assets" / source).read_bytes():
        raise RuntimeError(f"Traversal source changed: {source}")


def require(ok, reason):
    if not ok:
        raise RuntimeError(reason)


def rows(path):
    return [line for line in path.read_text().splitlines() if line.split(",")[0].isdigit()]


def environment(script, storage):
    env = dict(os.environ, LC_ALL="C", JUDAS_WINDOW_SIZE="1280x720", XDG_DATA_HOME=str(root / storage),
               JUDAS_TEST_SCRIPT=str(script), JUDAS_METADATA_TRACE="1")
    env.pop("JUDAS_DISABLE_FIXED", None)
    if options.reference:
        for key in ("JUDAS_NATIVE_ONLY", "JUDAS_FORBID_QUICKJS", "JUDAS_TRACE_FIXED"):
            env.pop(key, None)
        env["JUDAS_DISABLE_FIXED"] = "1"
    else:
        env.update(JUDAS_NATIVE_ONLY="1", JUDAS_FORBID_QUICKJS="1", JUDAS_TRACE_FIXED="1")
    return env


def run(name, action, frame, count):
    script = root / (name + ".txt")
    picture = root / (name + ".png")
    expected = f'EXPECT_BOUNDARY_ERROR {frame} "missing slot: No such file or directory"' if name == "missing" else ""
    script.write_text(f"""FRAMES {count}
FRAME_SECONDS 0.016666667
ENTITY 4003
ACTION {action} 1 {frame} {frame+1}
WAIT_SERVICES save 30000 {frame}
{expected}
SCREENSHOT {frame+4} {picture}
""")
    env = environment(script, "user")
    log, err = root / (name + ".log"), root / (name + ".trace")
    with log.open("w") as out, err.open("w") as trace:
        subprocess.run([launcher], cwd=launcher.parent, env=env, stdout=out, stderr=trace,
                       timeout=90, check=True)
    data = rows(log)
    require(len(data) == count, f"{name}: expected {count} rows, got {len(data)}")
    if options.reference:
        require(data == rows(options.reference / log.name), f"{name}: gameplay differs")
        require(picture.read_bytes() == (options.reference / picture.name).read_bytes(),
                f"{name}: status HUD differs")
    else:
        require("JSON-contexts=0" in log.read_text(), "unexpected metadata VM")
        trace = err.read_text()
        operation = "save" if name == "save" else "load"
        terminal = "failed" if name == "missing" else "completed"
        require(f"op={operation} state=queued busy=1" in trace and
                f"op={operation} state={terminal} busy=0" in trace,
                f"{name}: missing queued or terminal request state")
    print("PASS", name, count, flush=True)
    return [line.split(",")[2:14] for line in data]


missing = run("missing", "load_game", 3, 16)
require(not list(root.rglob("*.save")), "failed load wrote a save")
saved = run("save", "save_game", 85, 110)
require(len(list(root.rglob("traversal.save"))) == 1, "expected one Traversal save")
loaded = run("load", "load_game", 3, 28)
require(missing == saved[:16], "missing slot changed gameplay")
require(saved[85:] == loaded[3:], "fresh-process restore did not resume saved trajectory")
print("PASS failed load preserved world, checkpoint and 24 following frames restored")

# Confirm the harness still fails for an unexpected, mismatched or absent error.
for name, action, assertion, required in (
    ("unexpected", "ACTION load_game 1 3 4", "", "missing slot:"),
    ("wrong", "ACTION load_game 1 3 4", 'EXPECT_BOUNDARY_ERROR 3 "different"', "missing slot:"),
    ("absent", "", 'EXPECT_BOUNDARY_ERROR 3 "different"', "missing expected boundary error"),
):
    script = root / (name + ".txt")
    script.write_text(f"FRAMES 8\n{action}\nWAIT_SERVICES save 30000 3\n{assertion}\n")
    env = environment(script, name)
    result = subprocess.run([launcher], cwd=launcher.parent, env=env, capture_output=True, timeout=90)
    (root / (name + ".trace")).write_bytes(result.stderr)
    require(result.returncode == 1 and required.encode() in result.stderr, f"{name}: harness accepted wrong outcome")
print("PASS unexpected, mismatched and absent errors all fail the harness")
