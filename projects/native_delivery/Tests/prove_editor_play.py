"""Exercise normal toolbar Play/Stop on a disposable Browser Player Lab project."""
from argparse import ArgumentParser
import hashlib
import json
import os
from pathlib import Path
import re
import secrets
import shutil
import subprocess
from tempfile import TemporaryDirectory
import time

REPO = Path(__file__).resolve().parents[3]
LAB = REPO / "projects/browser_player_lab"


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def toolbar(editor, project, evidence, steps, backend, *, installed=False):
    evidence.mkdir()
    prefix = evidence / "toolbar"
    env = dict(os.environ, JUDAS_ENGINE_ROOT=str(REPO), JUDAS_GRAPHICS=backend,
               JUDAS_TRACE_FIXED="1", JUDAS_EDITOR_AUTOTEST=str(prefix),
               JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES="1", XDG_DATA_HOME=str(evidence / "user"),
               XDG_CONFIG_HOME=str(evidence / "config"), XDG_STATE_HOME=str(evidence / "state"))
    if installed:
        env.pop('JUDAS_ENGINE_ROOT')
    out, err = evidence / "stdout.log", evidence / "editor.log"
    with out.open("wb") as stdout, err.open("wb") as stderr:
        proc = subprocess.Popen([editor, project], env=env, cwd=project.parent, stdout=stdout, stderr=stderr)
        pos, outpos = 0, 0
        try:
            for index, (label, mutation) in enumerate(steps):
                if mutation:
                    mutation()
                begin = time.monotonic()
                if index == 0:
                    Path(f"{prefix}.{index}.capture").touch()
                if label == "cancel":
                    Path(f"{prefix}.{index}.cancel").touch()
                Path(f"{prefix}.{index}.play").touch()
                while proc.poll() is None and time.monotonic() - begin < 180:
                    log = err.read_bytes()[pos:]
                    if f"[editor Play check] finished {index}\n".encode() in log:
                        break
                    time.sleep(.025)
                else:
                    raise RuntimeError(f"Editor did not complete {label}. Inspect {err}")
                maps = Path(f"/proc/{proc.pid}/maps").read_text()
                require("/editor-play/compile-" not in maps, f"{label} module still mapped after Stop")
                text = out.read_bytes()[outpos:]
                pos += len(log)
                outpos += len(text)
                yield label, log.decode(errors="replace"), text.decode(errors="replace")
            Path(f"{prefix}.{len(steps)}.quit").touch()
            require(proc.wait(timeout=30) == 0, f"editor returned {proc.returncode}")
        finally:
            if proc.poll() is None:
                proc.terminate()
                proc.wait(timeout=15)


def run(args):
    args.evidence.mkdir(parents=True, exist_ok=False)
    link = args.editor.resolve().with_name("judas-editor.map")
    link_text = link.read_text(errors="replace")
    require("libjudas_native_engine.a" in link_text and "libjudas_quickjs" not in link_text and
            "libjudas_engine.a" not in link_text and "JS_NewRuntime" not in link_text,
            "editor link map must contain only the compiled script runtime")
    symbols = subprocess.check_output(["nm", "-C", args.editor], text=True)
    require("JudasCompiled::projectModules()" in symbols and " JS_NewRuntime" not in symbols and
            " JS_Eval" not in symbols, "unexpected script runtime in editor")
    results = {"editor": str(args.editor), "sha256": hashlib.sha256(args.editor.read_bytes()).hexdigest(),
               "link_map_sha256": hashlib.sha256(link.read_bytes()).hexdigest(),
               "backend": args.backend, "cycles": []}
    with TemporaryDirectory(dir=args.evidence, prefix="Play ü ") as temp:
        work = Path(temp)
        game = work / "Game"
        shutil.copytree(LAB, game, ignore=shutil.ignore_patterns("Saves", ".cache"))
        project = next(game.glob("*.judasproj"))
        motor, player = game / "Assets/motor.js", game / "Assets/player.js"
        # Unique source bytes guarantee a real cold compile without deleting
        # any existing cache. The real gameplay and imports remain in place.
        suffix = "\n// independent editor run " + secrets.token_hex(8) + "\n"
        original = motor.read_text() + suffix
        changed = original.replace("Player: WASD", "Edited motor: WASD")
        require(original != changed, "missing authored start marker")
        motor.write_text(original)
        player.write_text(player.read_text() + suffix)
        def edit_motor():
            stamp = motor.stat()
            motor.write_text(changed)
            os.utime(motor, ns=(stamp.st_atime_ns, stamp.st_mtime_ns))

        steps = [("cold", None), ("warm", None), ("edit", edit_motor),
                 ("broken", lambda: motor.write_text("export const invalid = ;\n")),
                 ("link", lambda: motor.write_text("export default class Motor {}\n")),
                 ("unsupported", lambda: motor.write_text(original+"export const pending = await Promise.resolve(1);\n")),
                 ("cancel", lambda: motor.write_text(original+"// cancelled build\n")),
                 ("recover", lambda: motor.write_text(changed)),
                 ("revert", lambda: motor.write_text(original))]
        for session, sequence in (("first", steps), ("fresh", [("restart", None)])):
            for label, log, output in toolbar(args.editor, project, args.evidence / session, sequence, args.backend):
                require("toolbar Play activated: PASS" in log and "FAIL" not in log, f"{label} toolbar")
                require("without a live image: PASS" in log, f"{label} Stop did not release the image")
                if label == "cancel":
                    require("rejected Native Play cancelled" in log and "PLAYER_PROBE" not in output and
                            "CompiledScript owner=" not in log, "Cancel started a world")
                    item = {"name": label}
                elif label in ("broken", "link", "unsupported"):
                    path = "player" if label == "link" else "motor"
                    diagnostic = re.search(r"Assets/"+path+r"\.js:\d+:\d+: native-only: [^\n]+", log)
                    require(diagnostic and " rejected " in log, f"{label} no source diagnostic")
                    require("CompiledScript owner=" not in log and "PLAYER_PROBE" not in output and
                            " started steps=" not in log, f"{label} executed obsolete code")
                    item = {"name": label, "diagnostic": diagnostic[0]}
                else:
                    require("toolbar Stop activated: PASS" in log, f"{label} Stop button")
                    records = re.findall(r"\[native Play\].*? in (\d+) ms (\{.*\})", log)
                    require(len(records) == 1, f"{label} expected a single compiler result")
                    elapsed, data = records[0]
                    data = json.loads(data)
                    expected = {"cold": ["Assets/motor.js", "Assets/player.js"], "edit": ["Assets/motor.js"]}
                    require(sorted(data["built"]) == expected.get(label, []), f"{label} {data}")
                    require(sorted(data["built"] + data["reused"]) == expected["cold"], f"{label} registry")
                    if label in ("warm", "recover", "revert", "restart"):
                        require(data["warm"], f"{label} failed to reuse exact graph")
                    require("CompiledScript owner=13 slot=1 phase=start" in log and
                            "CompiledScript owner=13 slot=1 phase=destroy" in log, f"{label} lifecycle")
                    require(re.search(r"started steps=[1-9]\d* diagnostics=0 console=[1-9]", log),
                            f"{label} script diagnostics or no simulation")
                    marker = "Edited motor: WASD" if label in ("edit", "recover") else "Player: WASD"
                    require(output.count(marker) == 1 and "PLAYER_PROBE " in output, f"{label} wrong gameplay")
                    probes = [json.loads(line.split("PLAYER_PROBE ", 1)[1]) for line in output.splitlines()
                              if "PLAYER_PROBE " in line]
                    require(probes[0]["sequence"] == 5 and probes[-1]["state"]["time"] > 0,
                            f"{label} expected fresh player state and live fixed updates")
                    frame = re.search(r"first Game frame ([0-9.]+) ms", log)
                    require(frame, f"{label} no submitted Game frame")
                    item = {"name": label, "ms": int(elapsed), "first_game_ms": float(frame[1]), **data}
                print("PASS", item, flush=True)
                results["cycles"].append(item)
                (args.evidence / "result.json").write_text(json.dumps(results, indent=2)+"\n")


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("editor", type=lambda s: Path(s).absolute())
    parser.add_argument("evidence", type=lambda s: Path(s).absolute())
    parser.add_argument("--backend", choices=["vulkan", "opengl"], default="vulkan")
    run(parser.parse_args())
