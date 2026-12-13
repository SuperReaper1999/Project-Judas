#!/usr/bin/env python3
"""Exercise native Play, stopped controls and real reloads in one editor process."""
from argparse import ArgumentParser
from contextlib import contextmanager
from pathlib import Path
from tempfile import TemporaryDirectory
import ctypes
import hashlib
import json
import os
import re
import secrets
import shlex
import shutil
import signal
import subprocess
import time

from prove_editor_play import LAB, require


def sha(file):
    return hashlib.sha256(file.read_bytes()).hexdigest()


@contextmanager
def launch(editor, desktop, project, evidence, env):
    with (evidence / "stdout.log").open("wb") as out, (evidence / "editor.log").open("wb") as err:
        if desktop:
            command = shlex.split(re.search(r"^Exec=(.+)$", desktop.read_text(), re.M)[1])
            require(command[-1] in ("%f", "%F") and Path(command[0]).samefile(editor),
                    "desktop entry must start the specified editor")
            # Adopt only the process launched by this test, never an existing editor.
            require(ctypes.CDLL(None).prctl(36, 1, 0, 0, 0) == 0, "cannot supervise desktop launch")
            subprocess.run(["gio", "launch", desktop, project], stdout=out, stderr=err,
                           cwd=Path.home(), env=env, timeout=20, check=True)
            children = Path(f"/proc/self/task/{os.getpid()}/children")
            deadline = time.monotonic() + 10
            while True:
                pids = [int(p) for p in children.read_text().split()
                        if Path(f"/proc/{p}/exe").resolve() == editor]
                if len(pids) == 1:
                    break
                require(time.monotonic() < deadline, "expected exactly one disposable editor child")
                time.sleep(.05)
            pid = pids[0]
            proc = None
        else:
            proc = subprocess.Popen([editor, project], stdout=out, stderr=err, cwd=Path.home(), env=env)
            pid = proc.pid
        exited = None

        def poll():
            nonlocal exited
            if proc:
                return proc.poll()
            if exited is None:
                waited, status = os.waitpid(pid, os.WNOHANG)
                if waited:
                    exited = os.waitstatus_to_exitcode(status)
            return exited

        try:
            yield pid, poll
        finally:
            if poll() is None:
                os.kill(pid, signal.SIGTERM)
                deadline = time.monotonic() + 12
                while poll() is None and time.monotonic() < deadline:
                    time.sleep(.05)
                if poll() is None:
                    os.kill(pid, signal.SIGKILL)
                    if proc:
                        proc.wait()
                    else:
                        os.waitpid(pid, 0)


def run(editor, desktop, evidence, backend):
    evidence.mkdir(parents=True, exist_ok=False)
    link = editor.with_name("judas-editor.map")
    text = link.read_text(errors="replace")
    require("libjudas_native_engine.a" in text and "libjudas_quickjs" not in text and
            "JS_NewRuntime" not in text and "DesktopDebugger.cpp.o" in text, "wrong editor image")
    result = dict(editor=str(editor), binary=sha(editor), linkMap=sha(link), backend=backend)
    if desktop:
        result.update(launcher=str(desktop), launcherHash=sha(desktop))
    prefix = evidence / "toolbar"
    cycle = str(prefix) + ".0"
    env = dict(os.environ, JUDAS_GRAPHICS=backend, JUDAS_EDITOR_AUTOTEST=str(prefix),
               JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES="1", XDG_DATA_HOME=str(evidence / "user"),
               XDG_CONFIG_HOME=str(evidence / "config"), XDG_STATE_HOME=str(evidence / "state"))
    env.pop("JUDAS_ENGINE_ROOT", None)
    with TemporaryDirectory(dir=evidence, prefix="Native Play ") as temp:
        game = Path(temp) / "Game"
        shutil.copytree(LAB, game, ignore=shutil.ignore_patterns("Saves", ".cache"))
        project = next(game.glob("*.judasproj"))
        motor, player = game / "Assets/motor.js", game / "Assets/player.js"
        source = motor.read_text() + "\n// independent " + secrets.token_hex(8) + "\n"
        motor.write_text(source)
        original = sha(player)
        require("super.uiUpdate();" in player.read_text().splitlines()[9], "player breakpoint moved")
        Path(cycle + ".debug").write_text("Assets/player.js\n10\n")
        Path(cycle + ".play").touch()
        log = evidence / "editor.log"
        output = evidence / "stdout.log"

        def read(file):
            return file.read_text(errors="replace")

        def probes():
            return [json.loads(s) for s in re.findall(r"PLAYER_PROBE (\{.*\})", read(output))]

        with launch(editor, desktop, project, evidence, env) as (pid, poll):
            def wait(predicate, description, seconds=100):
                deadline = time.monotonic() + seconds
                while not predicate():
                    require(poll() is None, "editor exited before " + description)
                    require(time.monotonic() < deadline, "timeout waiting for " + description)
                    time.sleep(.04)

            wait(lambda: "[editor debug] ready" in read(log) and probes(), "first gameplay sample")
            stops = re.findall(r"\[editor debug\] stop .*?\n\[editor debug\] ([^ \n]+) uiUpdate variables=(\d+) snapshot=(\d+)", read(log))
            positions = [s[0].split(":")[:2] for s in stops]
            require(positions == [["Assets/player.js", "10"], ["Assets/motor.js", "40"],
                                  ["Assets/motor.js", "41"], ["Assets/player.js", "11"]], str(stops))
            require(all(int(n) > 0 and exact == "1" for _, n, exact in stops)
                    and read(log).count("frames=2") >= 2, "missing live scopes or parent frame")
            result["stops"] = stops
            result["before"] = probes()[-1]
            motor.write_text(source + "\nexport const broken = ;\n")
            Path(cycle + ".reload-0").touch()
            wait(lambda: "[editor debug] reload 0 " in read(log), "rejected edit")
            require(re.search(r"reload 0 Reload rejected: .*motor.js:\d+:\d+:", read(log)),
                    "missing source diagnostic for rejected edit")
            wait(lambda: probes()[-1]["sequence"] > result["before"]["sequence"], "old session still advancing")
            result["rejected"] = probes()[-1]
            edited = source.replace("Player: WASD", "Reloaded motor: WASD")
            require(edited != source, "missing motor start marker")
            motor.write_text(edited)
            Path(cycle + ".reload-1").touch()
            wait(lambda: "[editor debug] reload 1 " in read(log) and "Reloaded motor: WASD" in read(output),
                 "successful edit")
            wait(lambda: "PLAYER_PROBE " in read(output).split("Reloaded motor: WASD")[-1],
                 "post-reload gameplay")
            after = read(output).split("Reloaded motor: WASD")[-1]
            result["after"] = json.loads(re.search(r"PLAYER_PROBE (\{.*\})", after)[1])
            require(result["after"]["sequence"] == 5 and not result["after"]["restored"] and
                    result["after"]["state"]["time"] >= result["rejected"]["state"]["time"] > 0,
                    "public state was lost or temporary fields survived reload")
            require("reload 1 Native Play | 1 compiled, 1 reused" in read(log), "unexpected rebuild set")
            Path(cycle + ".capture").touch()
            Path(cycle + ".done").touch()
            wait(lambda: "[editor Play check] finished 0" in read(log), "Stop")
            remaining = [line for line in Path(f"/proc/{pid}/maps").read_text().splitlines()
                         if "/editor-play/compile-" in line]
            require(not remaining, f"stale code mapping after Stop: {remaining[:3]}")
            Path(str(prefix) + ".1.quit").touch()
            deadline = time.monotonic() + 30
            while poll() is None and time.monotonic() < deadline:
                time.sleep(.05)
            require(poll() == 0, "editor exit or navigation failure")
        require(sha(player) == original and motor.read_text() == edited, "editor rewrote source")
        require(re.search(r"started steps=[1-9]\d* diagnostics=0", read(log)), "faulted game")
        for suffix in (".stopped.png", ".png"):
            require(Path(cycle + suffix).stat().st_size > 1024, "missing editor capture")
        require(("renderer=Vulkan" in read(log)) == (backend == "vulkan"), "unexpected graphics backend")
        result.update(originalMotor=hashlib.sha256(source.encode()).hexdigest(), player=original, edit=sha(motor))
        (evidence / "result.json").write_text(json.dumps(result, indent=2) + "\n")
        print("PASS", backend, "real Play, four native stops, invalid edit, incremental reload, Stop")


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("editor", type=Path)
    parser.add_argument("evidence", type=Path)
    parser.add_argument("--desktop", type=Path)
    parser.add_argument("--backend", choices=["opengl", "vulkan"], default="vulkan")
    args = parser.parse_args()
    run(args.editor.resolve(), args.desktop and args.desktop.resolve(), args.evidence.resolve(), args.backend)
