"""Exercise source tools, Run Project and a standalone native export on Linux.

Use the same launcher layout as prove_compiled_projects.py. The project,
editor state, package and saves are disposable. Only evidence is retained.
"""
import argparse
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory

from compiled_matrix import HERE, REPO, digest
from player_trace import require, rows
from prove_browser import play, probes


def check(args, work):
    build, evidence = args.build, args.evidence
    project = work / "game/Browser_Player_Lab.judasproj"
    shutil.copytree(REPO / "projects/browser_player_lab", project.parent,
                    ignore=shutil.ignore_patterns("Saves", ".cache"))
    motor = project.parent / "Assets/motor.js"
    # Exercise a real source change even against a warm build.
    with motor.open("a") as output:
        output.write(f"\n// {work.name}\n")
    for key in list(os.environ):
        if key.startswith("JUDAS_"):
            del os.environ[key]
    os.environ.update(XDG_CONFIG_HOME=str(work / "config"), XDG_STATE_HOME=str(work / "state"),
                      XDG_DATA_HOME=str(work / "user"), JUDAS_GRAPHICS="vulkan", JUDAS_WINDOW_SIZE="1280x720",
                      JUDAS_TRACE_FIXED="1", JUDAS_METADATA_TRACE="1")

    def run(label, command, expected=0, **extra):
        # Capture both pipes until the child launched by Run Project also exits.
        result = subprocess.run(command, cwd=work, env=dict(os.environ, **extra),
                                capture_output=True, text=True, timeout=1500)
        (evidence / (label + ".log")).write_text(result.stdout)
        (evidence / (label + ".err")).write_text(result.stderr)
        require(result.returncode == expected, f"{label}: exit {result.returncode}, see {evidence}")
        return result.stdout + result.stderr

    def compiled(log):
        for phase in ("start", "destroy"):
            require("CompiledScript owner=13 slot=1 phase=" + phase in log, "missing " + phase)

    verify = [build / "judas_script_check", project]
    linked = run("check", verify)
    require("2 registered script modules; 0 compile/link failures" in linked and
            "PLAYER_PROBE" not in linked and "CompiledScript owner=" not in linked, "script checker")
    route = evidence / "run.txt"
    route.write_text("FRAMES 60\nFRAME_SECONDS 0.016666667\nENTITY 13\nAXIS move_y 1 5 45\nACTION jump 1 15 16\n")
    direct = [build / "judas", project]
    editor = [build / "judas_editor", project]
    baseline = run("direct", direct, JUDAS_TEST_SCRIPT=str(route))
    child = run("run-project", editor, JUDAS_TEST_SCRIPT=str(route), JUDAS_EDITOR_AUTOTEST_RUN="1",
                JUDAS_EDITOR_AUTOTEST=str(evidence / "run-editor"))
    for log in (child, baseline):
        compiled(log)
        require("JSON-contexts=0" in log, "unexpected metadata backend")
    trace = rows(evidence / "direct.log")
    require("run project: LAUNCHED" in child and len(trace) == 60 and
            trace == rows(evidence / "run-project.log"), "Run Project differs from direct launch")
    server = run("server", [build / "judas_server", project, "27998", "0.5"], JUDAS_GRAPHICS="none")
    compiled(server)
    require(re.search(r"fixedSteps=[1-9]\d* discardedCatchupSeconds=0\.000000", server), "dedicated simulation")
    print("PASS script check, direct vs Run Project and dedicated server", flush=True)

    package = work / "Impact"
    launcher = work / "PlayVulkan.sh"
    shutil.copy2(args.launcher, launcher)
    export = build / "judas_export"
    for label, cmd in (("mixed", [export, "--mixed", project, package]),
                       ("supplied", [export, project, package, build / "judas"])):
        log = run(label, cmd, 2)
        require("cannot export" in log and not package.exists(), label + " bypassed native export")
    log = run("editor-export", editor, JUDAS_EDITOR_AUTOTEST=str(evidence / "export-editor"),
              JUDAS_EDITOR_AUTOTEST_EXPORT=str(package), JUDAS_EDITOR_AUTOTEST_EXPORT_SAVED="1")
    require("[editor export choice] Exported " in log and "FAIL" not in log, "editor saved export")
    player = package / "judas"
    run("link", [sys.executable, HERE / "audit_link.py", "--desktop", build, player])
    require("DesktopHost.cpp.o" not in (build / "judas-compiled.map").read_text(),
            "standalone player includes desktop loader")
    package_hash = digest(player)
    run("cli-export", [export, project, package])
    require(digest(player) == package_hash, "default CLI and editor export runtimes differ")
    run("author-export", [build / "judas_scene_author", "--build-project", project, package, "--native", REPO])
    require(digest(player) == package_hash, "authoring and editor export runtimes differ")
    wrapper = work / "run-source"
    wrapper.write_text("#!/bin/sh\nexec " + shlex.join(list(map(str, direct))) + "\n")
    wrapper.chmod(0o700)
    source = play(evidence, wrapper)
    with motor.open("a") as output:
        output.write("export const pending = await Promise.resolve(1);\n")
    for label, cmd in (("bad-check", verify), ("bad-run", direct), ("bad-export", [export, project, package])):
        rejection = run(label, cmd, 1, JUDAS_TEST_SCRIPT=str(route))
        require(re.search(r"Assets/motor\.js:\d+:\d+: native-only: .+", rejection), label + " source location")
        require("CompiledScript owner=" not in rejection and "PLAYER_PROBE" not in rejection, label + " stale code")
    require(digest(player) == package_hash, "failed export replaced good player")
    print("PASS editor, default CLI and scene author exports, standalone link audit and strict failures", flush=True)

    # The previously exported game must still run with the source now broken.
    # Leave only the shell helper needed by the user's launcher on PATH.
    shell = work / "shell"
    shell.mkdir()
    (shell / "dirname").symlink_to(shutil.which("dirname"))
    os.environ["PATH"] = str(shell)
    packaged = play(evidence, launcher)
    for name in ("start.log", "load.log"):
        require(probes(source / name) == probes(packaged / name), "different gameplay probes " + name)
        require(rows(source / name) == rows(packaged / name), "different simulation " + name)
    for name in ("first.png", "third.png", "loaded.png", "reset.png"):
        require(digest(source / name) == digest(packaged / name), "different screenshot " + name)
    print("PASS source vs exported launcher, 200 frames, 39 probes, four images, save, reload and reset")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ("build", "launcher", "scratch", "evidence"):
        parser.add_argument(field, type=lambda s: Path(s).resolve())
    args = parser.parse_args()
    args.evidence.mkdir(parents=True, exist_ok=False)
    with TemporaryDirectory(dir=args.scratch, prefix="desktop-") as temp:
        check(args, Path(temp))
