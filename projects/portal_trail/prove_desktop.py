"""Play the authored survey through the Linux exporter and Editor Play with isolated profiles."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "native_delivery/Tests"))
from player_trace import require, stage_player
from prove_editor_play import toolbar


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def events(text):
    rows = [json.loads(line.split("JS: PATROL ", 1)[1]) for line in text.splitlines() if "JS: PATROL " in line]
    require(rows and rows[0]["event"] == "boot" and rows[0]["access"] == "unavailable",
            "desktop must open in touch mode with GPS unavailable")
    require(all(r["input"] == "touch" and not r["event"].endswith("-failed") for r in rows),
            "unexpected desktop event")
    return rows


def prove(build, game, out):
    out.mkdir(parents=True)
    report = {}
    survey = json.loads((game / "survey.json").read_text())
    extent = survey["extent"]
    require(survey["mapSha256"] == digest(game / "Assets/map.png"), "map changed since authoring")
    report["map"] = survey["mapSha256"]
    with TemporaryDirectory(prefix="rift-", dir=out) as scratch:
        tmp = Path(scratch)
        env = {k: v for k, v in os.environ.items() if not k.startswith("JUDAS_")}
        for name in ("CONFIG", "CACHE", "DATA", "STATE"):
            env[f"XDG_{name}_HOME"] = str(tmp / name)
        env.update(SDL_AUDIODRIVER="dummy", JUDAS_GRAPHICS="opengl", JUDAS_VSYNC="0")
        source = tmp / "source"
        shutil.copytree(game, source)
        project = source / "Rift_Patrol.judasproj"
        package = tmp / "export"
        with (out / "export.log").open("w") as log:
            stage_player(build, "native", project, package, log, env)
        report["executable"] = digest(package / "judas")
        require(digest(package / "Assets/map.png") == report["map"], "map missing in exported game")

        def play(label, first, stop, wide):
            width, height = ((1408, 844) if wide else (720, 1400))
            commands = ["LOG_EVERY 0", "FRAME_SECONDS 0.016666667", "WAIT_SERVICES save 12000 3",
                        "WAIT_SERVICES save 12000 8", f"SCREENSHOT 15 {out}/{label}-start.png"]
            frame = 23
            expected = [("load-completed" if first else "list-completed", first)]
            for index in range(first, stop):
                site = survey["sites"][index]

                def axis(key, pixels):
                    return round((site[key]-extent["min"][key]) * pixels /
                                 (extent["max"][key]-extent["min"][key]))

                x = 34 + axis("x", 652)
                y = (34 if wide else 164) + axis("z", 776)
                commands.extend([f"POINTER_DOWN {x} {y} {frame}", f"POINTER_UP {x} {y} {frame+2}"])
                frame += 115
                x, y = (1048, 435) if wide else (360, 1128)
                commands.extend([f"POINTER_DOWN {x} {y} {frame}", f"POINTER_UP {x} {y} {frame+2}",
                                 f"WAIT_SERVICES save 12000 {frame+2}"])
                expected.extend([("travel-" + site["id"], index), ("arrived", index),
                                 ("sealed-" + site["id"], index+1), ("save-completed", index+1)])
                frame += 25
            commands.append(f"SCREENSHOT {frame} {out}/{label}-end.png")
            route = out / (label + ".txt")
            route.write_text(f"FRAMES {frame+8}\n" + "\n".join(commands) + "\n")
            log = out / (label + ".log")
            with log.open("w") as stream:
                subprocess.run([package / "judas"], env=dict(env, JUDAS_TEST_SCRIPT=str(route),
                               JUDAS_WINDOW_SIZE=f"{width}x{height}"), cwd=package, check=True,
                               stdout=stream, stderr=subprocess.STDOUT, timeout=150)
            rows = events(log.read_text())
            require([(r["event"], r["sealed"]) for r in rows[1:]] == expected, f"{label} route mismatch, see {log}")
            slots = list((tmp / "DATA").rglob("*.save"))
            require(len(slots) == 1 and slots[0].name == "patrol.save" and slots[0].parent.name == "ProgressSlots",
                    "expected one progress slot and no full-world slots")
            report[label] = dict(events=rows, slot=digest(slots[0]), bytes=slots[0].stat().st_size)
            print("PASS", label, (width, height), first, "to", stop, flush=True)
            return slots[0]

        slot = play("close", 0, 1, False)
        editor = out / "editor"

        def seed_editor():
            # The editor must first ignore the player slot. Only seed its private copy for cycle two.
            relative = slot.relative_to(tmp / "DATA")
            target = editor / "user" / relative.parent.parent / "EditorProgressSlots" / slot.name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(slot, target)

        # toolbar() creates its evidence directory, so seed just before first Play.
        def seed_player():
            shutil.copytree(tmp / "DATA", editor / "user", dirs_exist_ok=True)

        for label, err, outlog in toolbar(build / "judas_editor", project, editor,
                                          [("empty", seed_player), ("restored", seed_editor)], "opengl"):
            rows = events(outlog + "\n" + err)
            expected = ("list-completed", 0) if label == "empty" else ("load-completed", 1)
            require([(r["event"], r["sealed"]) for r in rows[1:]] == [expected], "Editor Play " + label)
            report["editor-" + label] = rows
            print("PASS Editor Play", label, flush=True)
        require(report["close"]["slot"] == digest(editor / "user" / slot.relative_to(tmp / "DATA")),
                "Editor Play touched the player profile")
        play("continue", 1, 3, True)
        play("finished", 3, 3, False)
        require(report["continue"]["slot"] == report["finished"]["slot"], "cold load rewrote progress")
    (out / "results.json").write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("build", "game", "out"):
        parser.add_argument("--" + key, required=True, type=Path)
    args = parser.parse_args()
    prove(args.build.resolve(), args.game.resolve(), args.out.resolve())
