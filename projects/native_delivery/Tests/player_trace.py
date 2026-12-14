"""Shared strict native and mixed launcher trace comparisons."""
import hashlib
import json
import os
import re
import subprocess


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def same(left, right):
    # Python equality alone accepts false for zero and true for one.
    return json.dumps(left, sort_keys=True) == json.dumps(right, sort_keys=True)


def rows(path):
    return [line for line in path.read_text().splitlines() if line.split(",")[0].isdigit()]


def run_trace(launcher, root, reference_root, name, entity, count, commands):
    route = root / (name + ".txt")
    log = root / (name + ".log")
    route.write_text(f"FRAMES {count}\nFRAME_SECONDS 0.016666667\nENTITY {entity}\n" + commands)
    env = dict(os.environ, XDG_DATA_HOME=str(root / "user"), JUDAS_TEST_SCRIPT=str(route),
               JUDAS_WINDOW_SIZE="1280x720", JUDAS_METADATA_TRACE="1")
    for key in ("JUDAS_NATIVE_ONLY", "JUDAS_FORBID_QUICKJS", "JUDAS_TRACE_FIXED", "JUDAS_DISABLE_FIXED"):
        env.pop(key, None)
    if reference_root:
        env["JUDAS_DISABLE_FIXED"] = "1"
    else:
        env.update(JUDAS_NATIVE_ONLY="1", JUDAS_FORBID_QUICKJS="1", JUDAS_TRACE_FIXED="1")
    if "JUDAS_TRACE_BINDINGS" in env:
        player = launcher.parent / "Impact/judas"
        (root / (name + ".sha256")).write_text(hashlib.sha256(player.read_bytes()).hexdigest() + "\n")
    with log.open("w") as out, (root / (name + ".trace")).open("w") as err:
        subprocess.run([launcher], cwd=launcher.parent, env=env, stdout=out, stderr=err, timeout=90, check=True)
    result = rows(log)
    require(len(result) == count, f"{name}: expected {count} frames")
    contexts = re.search(r"JSON-contexts=(\d+)", log.read_text())
    require(contexts, f"{name}: missing metadata trace")
    if reference_root:
        require(int(contexts[1]) > 0, f"{name}: expected the mixed player")
        reference = rows(reference_root / log.name)
        require(len(reference) == count, "reference length mismatch")
        for i, (actual, expected) in enumerate(zip(result, reference)):
            require(actual == expected, f"{name} frame {i}: {actual} vs {expected}")
    else:
        require(int(contexts[1]) == 0, "metadata VM created")
    return [tuple(map(float, line.split(",")[2:14])) for line in result]
