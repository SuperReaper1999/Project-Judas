"""Replay the external, checksum-pinned 2.1 Moon Laundrette control with a relocated Linux SDK."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
from tempfile import TemporaryDirectory

from compiled_matrix import digest
from player_trace import require, same
from prove_editor_play import toolbar

INVENTORY = "898ed4fe23048a271f4a37c5935774d9f655593e6eaaf70832505e3b9f45413c"


def events(log):
    return [json.loads(line.partition("JS: MOON ")[2]) for line in log.splitlines()
            if line.startswith("JS: MOON ")]


def prove(sdk, control, scratch, out):
    require(digest(control / "SHA256SUMS") == INVENTORY, "unexpected 2.1 baseline inventory")
    verify = ["sha256sum", "-c", "--quiet", "SHA256SUMS"]
    subprocess.run(verify, cwd=control, check=True)
    out.mkdir(parents=True)
    baseline = control / "Baseline"
    saved = json.loads((baseline / "save-inspect.json").read_text())
    expected = json.loads((baseline / "proof.json").read_text())
    require(saved["build"].startswith("2.1.0-"), "not a published 2.1 save")
    report = dict(sdk=json.loads((sdk / "BUILD_INFO.json").read_text()),
                  original=saved, originalSlot=digest(baseline / "night-shift.save"), routes={})
    for key in list(os.environ):
        if key.startswith("JUDAS_"):
            del os.environ[key]
    with TemporaryDirectory(dir=scratch, prefix="Moon 2.1 ") as tmp:
        work = Path(tmp)
        for key in ("DATA", "CONFIG", "CACHE", "STATE"):
            os.environ["XDG_" + key + "_HOME"] = str(work / key)
        os.environ.update(JUDAS_WINDOW_SIZE="1280x720", JUDAS_GRAPHICS="opengl",
                          SDL_AUDIODRIVER="dummy", JUDAS_VSYNC="0", JUDAS_TRACE_FIXED="1")
        game = work / "MoonLaundrette"
        shutil.copytree(control / game.name, game)
        project = game / "Moon_Laundrette.judasproj"

        def run(name, cmd, user, route=None, shots=()):
            env = dict(os.environ, XDG_DATA_HOME=str(work / user))
            if route:
                script = out / (name + ".txt")
                commands = (control / "Replay" / (route + ".txt")).read_text().rstrip() + "\n"
                for frame in shots:
                    commands += f"SCREENSHOT {frame} {out / (name + str(frame) + '.png')}\n"
                script.write_text(commands)
                env["JUDAS_TEST_SCRIPT"] = str(script)
            log = out / (name + ".log")
            with log.open("w") as output:
                subprocess.run(cmd, cwd=work, env=env, stdout=output, stderr=subprocess.STDOUT,
                               check=True, timeout=600)
            if route:
                reference = events((baseline / (route + "-gameplay.log")).read_text())
                actual = events(log.read_text())
                require(reference and same(actual, reference), f"{name} disagrees with 2.1, see {log}")
                report["routes"][name] = actual
                print("PASS", name, len(actual), "matching 2.1 events", actual[-1], flush=True)
                return actual

        run("checker", [sdk / "judas_script_check", project], "author")
        run("source", [sdk / "judas", project], "author", "author", (3, 31))
        for _, log, stdout in toolbar(sdk / "judas_editor", project, out / "editor",
                                      [("cold", None)], "opengl", installed=True):
            require("toolbar Play activated: PASS" in log and "toolbar Stop activated: PASS" in log
                    and "FAIL" not in log and events(stdout)[0]["event"] == "fresh", "editor Play")
            print("PASS 2.1 project Editor Play and Stop", flush=True)
        package = work / "export"
        run("export", [sdk / "judas_export", project, package], "author")
        moved = work / "Relocated Game"
        package.rename(moved)
        player = moved / "judas"
        report["player"] = digest(player)
        receipt = json.loads((moved / "BUILD_PROVENANCE.json").read_text())
        require(receipt["runtime"] == report["sdk"] == receipt["exporter"] and
                receipt["runtime_sha256"] == report["player"] != digest(sdk / "judas"), "stale player")
        for original in (control / game.name).rglob("*.js"):
            require(digest(original) == digest(moved / original.relative_to(control / game.name)),
                    "changed script " + original.name)
        relative = Path("judas/games") / saved["project"] / "Saves/Slots/night-shift.save"
        slot = work / "old" / relative
        slot.parent.mkdir(parents=True)
        shutil.copyfile(baseline / "night-shift.save", slot)
        old = run("published-slot", [player], "old", "cold-load", (48, 78))
        require(same(old[1], expected["reload"]) and same(old[-1], expected["resumed"]),
                "published save did not continue")
        fresh = run("write", [player], "new", "write-slot")
        report["newSlot"] = digest(work / "new" / relative)
        new = run("new-slot", [player], "new", "cold-load", (48, 78))
        require(same(old, new) and same(new[-1], fresh[-1]), "new slot continuity")
        report["screenshots"] = {}
        for frame in (48, 78):
            image = digest(out / f"published-slot{frame}.png")
            require(image == digest(out / f"new-slot{frame}.png"), f"slot visuals changed at frame {frame}")
            report["screenshots"][frame] = image
        for route in ("full-shift", "strikes", "hand-wash"):
            run(route, [player], route, route)
    subprocess.run(verify, cwd=control, check=True)
    (out / "report.json").write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("sdk", "control", "scratch", "out"):
        parser.add_argument(arg, type=lambda s: Path(s).resolve())
    prove(**vars(parser.parse_args()))
