"""Create one editable Water Review and check Editor Play and a relocated Linux game.

Use a fresh output directory inside the guarded workspace. No desktop profiles
or saves are reused. All graphics configurations run sequentially.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]
CELLS = [(api, size) for api in ("opengl", "vulkan") for size in ("1280x720", "1920x1080")]


def run(out, name, command, env=None, cwd=ROOT):
    out.mkdir(exist_ok=True, parents=True)
    config = {**os.environ, "SDL_AUDIODRIVER": "dummy", "JUDAS_ENGINE_ROOT": str(ROOT),
              **(env or {})}
    log = out / (name + ".log")
    # Editor evidence can arrive on stderr while a buffered stdout JSON row
    # spans two writes. Keep both streams, without tearing telemetry records.
    with log.open("wb") as stream, tempfile.TemporaryFile(dir=out) as diagnostics:
        try:
            subprocess.run(command, cwd=cwd, env=config, stdout=stream, stderr=diagnostics,
                           timeout=240, check=True)
        finally:
            stream.write(b"\n")
            diagnostics.seek(0)
            shutil.copyfileobj(diagnostics,stream)
    data = log.read_text()
    for failure in ("Grid water paused", "Script error", "Shader compile error", "Grid water rendering failed"):
        assert failure not in data, (log, failure)
    return data


def editor(build, out, project, api, size):
    out.mkdir(exist_ok=True, parents=True)
    for suffix in ("0.play", "0.resident", "0.capture", "0.drive", "1.quit"):
        (out / ("run." + suffix)).touch()
    env = dict(JUDAS_GRAPHICS=api, JUDAS_EDITOR_AUTOTEST=str(out / "run"),
               JUDAS_EDITOR_AUTOTEST_PLAY_SIZE="1", JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES="1")
    if size == "1920x1080":
        env["JUDAS_EDITOR_AUTOTEST_1080"] = "1"
    data = run(out, "editor", [build / "judas_editor", project], env)
    assert "finished 0" in data and "diagnostics=0" in data, out
    assert ("renderer=Vulkan" in data) == (api == "vulkan"), out
    assert struct.unpack(">II", (out / "run.0.png").read_bytes()[16:24]) == tuple(map(int, size.split("x")))
    return data


def player(game, out, api, size, name, route):
    out.mkdir(exist_ok=True, parents=True)
    f = out / (name + ".route")
    f.write_text(route + "\nEXPECT_VIEWPORT " + size.replace("x", " ") + " 25\n")
    env = dict(JUDAS_ENGINE_ROOT=str(game / "engine"), JUDAS_GRAPHICS=api,
               JUDAS_TEST_SCRIPT=str(f), JUDAS_WINDOW_SIZE=size, XDG_DATA_HOME=str(out / "data"))
    data = run(out, name, [game / "judas"], env, game)
    assert ("[Graphics] created Vulkan device" if api == "vulkan" else
            "[Graphics] created OpenGL") in data, out
    return data


def records(data, tag):
    return {v[0]: v for v in map(json.loads, re.findall(r"JS: " + tag + r" (\[.*\])", data))}


def beach(game, out, api, size):
    route = """FRAMES 2390
FRAME_SECONDS 0.016666667
AXIS move_y 1 40 255
ACTION jump 1 201 254
AXIS move_y -1 270 490
ACTION low 1 370 371
ACTION high 1 875 876
ACTION view 1 402 403
SAVE_SLOT test-water-review 930
WAIT_SERVICES save 30000 944
"""
    for i, name in [(30, "sand"), (160, "wade"), (229, "swim"), (800, "ebb"), (2350, "high")]:
        route += f"SCREENSHOT {i} {out}/{name}.png\n"
    fresh = player(game, out, api, size, "fresh", route)
    rows = records(fresh, "BEACH")
    assert rows[30][2] and rows[30][3] == 0
    assert any(r[2] and .05 < r[3] < .6 for r in rows.values())
    assert any(not r[2] and r[3] > .6 and r[1]["x"] < -3 for r in rows.values())
    assert rows[780][2] and rows[780][3] == 0 and rows[780][1]["x"] > 2.5
    assert rows[840][7] > 30 and rows[2340][6] > 30
    assert rows[2340][4]["y"] > rows[840][4]["y"] + .2
    assert all(abs(r[5] - rows[0][5] - r[6] + r[7]) < 1e-5 for r in rows.values())
    cold = player(game, out, api, size, "cold", """FRAMES 1470
FRAME_SECONDS 0.016666667
LOAD_SLOT test-water-review 2
WAIT_SERVICES save 30000 2
""")
    restore = json.loads(re.search("JS: REVIEW_RESTORE (.*)", cold)[1])
    assert 930 <= restore["tick"] <= 945 and restore["overview"]
    resumed = records(cold, "BEACH")
    for tick in range(960, 2371, 30):
        assert rows[tick] == resumed[tick], (out, tick, rows[tick], resumed[tick])
    print("Beach walk, wade, swim, return, ebb and refloat. Matched 48 resumed records", out, flush=True)


def switch(name):
    action = name.lower()
    return f"""ACTION {action} 1 2 3
WAIT_SERVICES scene 30000 4
EXPECT_SCENE Scenes/{name}.judas 5
"""


def river(game, out, api, size):
    route = f"""FRAMES 857
FRAME_SECONDS 0.016666667
{switch("River")}
ACTION gate 1 124 125
ACTION view 1 420 421
ACTION pump 1 610 611
ACTION save 1 725 726
WAIT_SERVICES save 30000 730
SAVE_SLOT test-water-river 161
WAIT_SERVICES save 30000 175
SCREENSHOT 90 {out}/gate.png
SCREENSHOT 230 {out}/bend.png
SCREENSHOT 390 {out}/outlet.png
SCREENSHOT 750 {out}/pump.png
"""
    rows = records(player(game, out, api, size, "river", route), "GATE")
    assert not rows[100][1] and rows[100][2] < 1 and rows[100][9:] == [0, 0]
    assert rows[220][1] and rows[220][2] > 3.7 and rows[220][9] > .3 and rows[220][10] == 0
    assert rows[400][10] > .3 and rows[600][6:8] == [0, 0]
    assert rows[840][3] and rows[840][6] > 1 and rows[840][7] > 1
    assert all(abs(r[5] + r[4] - rows[0][5]) < 1e-6 and 0 <= r[4] <= 1 for r in rows.values())
    cold = player(game, out, api, size, "river-cold", """FRAMES 456
FRAME_SECONDS 0.016666667
LOAD_SLOT test-water-river 2
WAIT_SERVICES save 30000 2
EXPECT_SCENE Scenes/River.judas 5
""")
    restore = json.loads(re.search("JS: GATE_RESTORE (.*)", cold)[1])
    assert 150 < restore["ticks"] < 180 and restore["open"] and not restore["pump"]
    resumed = records(cold, "GATE")
    for tick in range(180, 601, 20):
        assert rows[tick] == resumed[tick], (out, tick, rows[tick], resumed[tick])
    # Also take the normal F6/F7 route in a new process with the pump active.
    late = player(game, out, api, size, "pump-cold", f"""FRAMES 154
FRAME_SECONDS 0.016666667
{switch("River")}
ACTION load 1 20 21
WAIT_SERVICES save 30000 25
""")
    pump = json.loads(re.search("JS: GATE_RESTORE (.*)", late)[1])
    assert 715 <= pump["ticks"] <= 730 and pump["pump"] and pump["open"]
    after = records(late, "GATE")
    for tick in range(740, 841, 20):
        assert rows[tick] == after[tick], (out, tick, rows[tick], after[tick])
    print("River gate, bend, outlet, finite pump. Matched 22 mid-lift and 6 pumping records", out, flush=True)


def wind(game, out, api, size):
    rows = records(player(game, out, api, size, "wind", f"""FRAMES 1280
FRAME_SECONDS 0.016666667
{switch("Wind")}
AXIS move_x 1 44 45
SAVE_SLOT test-wind 96
WAIT_SERVICES save 30000 104
ACTION view 1 461 462
ACTION jump 1 540 541
ACTION view 1 770 771
AXIS move_x -1 880 881
ACTION gate 1 1070 1071
SCREENSHOT 30 {out}/still.png
SCREENSHOT 384 {out}/right.png
SCREENSHOT 514 {out}/close.png
SCREENSHOT 842 {out}/calm.png
SCREENSHOT 1230 {out}/left.png
"""), "WIND")
    assert rows[20][3] == 0 and rows[20][1] == 0
    assert 0 < rows[100][3] < rows[180][3] and rows[360][3] > 15
    assert rows[840][3] == 0 and rows[1240][3] == -24 and not rows[1240][2]
    assert rows[360][6]["x"] > rows[360][7]["x"] + .08
    assert rows[1240][7]["x"] < rows[840][7]["x"] - .08
    assert max(r[4] for r in rows.values() if 160 < r[0] < 440) > .04
    assert min(r[5] for r in rows.values() if 1000 < r[0]) < -.04
    assert all(abs(r[k][0] - rows[0][k][0]) < 1e-6 and r[k][1:] == [0, 0]
               for r in rows.values() for k in (8, 9))
    cold = player(game, out, api, size, "wind-cold", """FRAMES 450
FRAME_SECONDS 0.016666667
LOAD_SLOT test-wind 2
WAIT_SERVICES save 30000 2
EXPECT_SCENE Scenes/Wind.judas 5
""")
    restore = json.loads(re.search("JS: WIND_RESTORE (.*)", cold)[1])
    assert 90 <= restore["ticks"] <= 105 and restore["direction"] == 1 and restore["gust"]
    resumed = records(cold, "WIND")
    for tick in range(120, 521, 20):
        assert rows[tick] == resumed[tick], (out, tick, rows[tick], resumed[tick])
    print("Wind, gusts, opposite shelter, calm and reversal. Matched 21 resumed records", out, flush=True)


def surf(game, out, api, size):
    rows = records(player(game, out, api, size, "surf", f"""FRAMES 918
FRAME_SECONDS 0.016666667
{switch("Surf")}
ACTION jump 1 93 94
SAVE_SLOT test-surf 149
WAIT_SERVICES save 30000 153
ACTION view 1 255 256
ACTION view 1 357 358
ACTION pump 1 506 507
ACTION pump 1 854 855
SCREENSHOT 76 {out}/quiet.png
SCREENSHOT 154 {out}/pulse.png
SCREENSHOT 236 {out}/shoal.png
SCREENSHOT 299 {out}/runup.png
SCREENSHOT 470 {out}/backwash.png
SCREENSHOT 659 {out}/train.png
SCREENSHOT 749 {out}/bore.png
"""), "SURF")
    assert rows[75][6] == 0 and not rows[75][1]
    assert rows[150][1] and not rows[300][1] and rows[750][1]
    assert rows[210][3]["y"] > rows[75][3]["y"] + .18
    assert rows[210][5] > .45 and rows[330][5] < -.35
    assert rows[300][6] > .55 and rows[300][6] - rows[465][6] > .25
    assert rows[75][10] == 0 and rows[300][10] > .1 and rows[465][10] == 0
    assert all(abs(r[7] - r[8] + r[9] - 36) < 1e-6 for r in rows.values())
    cold = player(game, out, api, size, "surf-cold", """FRAMES 352
FRAME_SECONDS 0.016666667
LOAD_SLOT test-surf 2
WAIT_SERVICES save 30000 2
EXPECT_SCENE Scenes/Surf.judas 5
""")
    restore = json.loads(re.search("JS: SURF_RESTORE (.*)", cold)[1])
    assert 140 <= restore["ticks"] <= 157 and restore["active"] and 0 < restore["phase"] < 1
    resumed = records(cold, "SURF")
    for tick in range(165, 481, 15):
        assert rows[tick] == resumed[tick], (out, tick, rows[tick], resumed[tick])
    print("Pulse, lift, shoaling, run-up, recession and train. Matched 22 resumed records", out, flush=True)


def planet(game, out, api, size):
    rows = records(player(game, out, api, size, "planet", f"""FRAMES 842
FRAME_SECONDS 0.016666667
{switch("Planet")}
AXIS move_y 1 35 235
ACTION pump 1 93 94
SAVE_SLOT test-planet 240
WAIT_SERVICES save 30000 244
ACTION view 1 276 277
ACTION view 1 426 427
AXIS move_y 1 440 692
ACTION jump 1 441 638
SCREENSHOT 34 {out}/bank.png
SCREENSHOT 108 {out}/wave.png
SCREENSHOT 203 {out}/crossing.png
SCREENSHOT 336 {out}/lake.png
SCREENSHOT 469 {out}/swim-up.png
SCREENSHOT 672 {out}/landing.png
"""), "PLANET")
    assert rows[30][2] and rows[30][3] == 0 and rows[30][8]["x"] < -.08
    assert any(r[2] and r[3] > .05 for r in rows.values())
    assert not rows[240][2] and rows[240][3] > .55
    assert rows[240][1]["x"] < 0 and rows[240][1]["z"] < 0
    assert rows[690][4]["x"] > rows[90][4]["x"] + .25
    assert any(r[2] and r[3] == 0 and r[1]["x"] < -6 and r[8]["x"] > .05 for r in rows.values())
    assert max(abs(r[9]) for r in rows.values() if 93 < r[0] < 150) > .1
    assert all(abs(r[5] - rows[0][5]) < 1e-6 and r[6] == 0 and r[7] == 0 for r in rows.values())
    cold = player(game, out, api, size, "planet-cold", """FRAMES 217
FRAME_SECONDS 0.016666667
LOAD_SLOT test-planet 2
WAIT_SERVICES save 30000 3
EXPECT_SCENE Scenes/Planet.judas 5
""")
    restore = json.loads(re.search("JS: PLANET_RESTORE (.*)", cold)[1])
    assert 230 <= restore["tick"] <= 246
    resumed = records(cold, "PLANET")
    for tick in range(255, 436, 15):
        assert rows[tick] == resumed[tick], (out, tick, rows[tick], resumed[tick])
    print("Planet patch crossing, radial gravity, impulse and float. Matched 13 resumed records", out, flush=True)

    # Keep the shared project navigable from inside the game. Visit the
    # planet from every other script and check the return to the original beach.
    route = "FRAMES 240\nFRAME_SECONDS 0.016666667\n"
    path = ("River", "Planet", "Wind", "Planet", "Surf", "Planet", "Beach")
    for i, name in enumerate(path):
        t = 30 * (i + 1)
        route += f"ACTION {name.lower()} 1 {t} {t+1}\nWAIT_SERVICES scene 30000 {t+2}\n"
        route += f"EXPECT_SCENE Scenes/{name}.judas {t+4}\n"
    circuit = player(game, out, api, size, "circuit", route)
    for _, tag, _ in SCENES.values():
        assert f"JS: {tag} " in circuit, (out, tag)
    print("Five-scene review circuit", out, flush=True)


SCENES = {"beach": ("Beach", "BEACH", beach), "river": ("River", "GATE", river),
          "wind": ("Wind", "WIND", wind), "surf": ("Surf", "SURF", surf),
          "planet": ("Planet", "PLANET", planet)}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("build", type=Path)
    p.add_argument("output", type=Path)
    p.add_argument("--part", choices=("all", "prepare", "play"), default="all")
    p.add_argument("--cell", choices=[api + size for api, size in CELLS],
                   help="Run one renderer and resolution from a previously prepared export.")
    p.add_argument("--scene", choices=list(SCENES), help="Exercise just one scene from the shared game.")
    args = p.parse_args()
    scenes = [args.scene] if args.scene else list(SCENES)
    build, out = args.build.resolve(), args.output.resolve()
    if args.cell and args.part != "play":
        p.error("--cell requires --part play")
    if args.part != "play":
        out.mkdir(parents=True)
    for k in ("CACHE", "CONFIG", "DATA", "STATE"):
        os.environ[f"XDG_{k}_HOME"] = str(out / k.lower())
    project = out / "Review" / "WaterReview.judasproj"
    game = out / "relocated"
    if args.part != "play":
        run(out, "create", [build / "judas_water_review_tests", "--create", project.parent])
        # Open each scene as the startup document for real Editor Play. Restore
        # the normal beach entry point before the one shared export.
        original = project.read_bytes()
        try:
            for key in scenes:
                scene, tag, _ = SCENES[key]
                project.write_bytes(original.replace(b"Scenes/Beach.judas", f"Scenes/{scene}.judas".encode()))
                for api, size in CELLS:
                    data = editor(build, out / (api + size) / key, project, api, size)
                    assert f"JS: {tag} " in data, (api, size, key)
                    print("Editor", key, api, size, flush=True)
        finally:
            project.write_bytes(original)
        run(out, "export", [build / "judas_export", "--native", project, out / "full"])
        (out / "full").rename(game)
        shutil.copyfile(game / "BUILD_PROVENANCE.json", out / "BUILD_PROVENANCE.json")
    if args.part == "prepare":
        return
    print("Player", hashlib.sha256((game / "judas").read_bytes()).hexdigest(), flush=True)
    assert project.is_file() and not (out / "offline").exists()
    assert (game / "BUILD_PROVENANCE.json").read_bytes() == (out / "BUILD_PROVENANCE.json").read_bytes()
    project.parent.rename(out / "offline")
    try:
        for api, size in CELLS:
            if not args.cell or args.cell == api + size:
                for key in scenes:
                    SCENES[key][2](game, out / (api + size), api, size)
    finally:
        (out / "offline").rename(project.parent)


if __name__ == "__main__":
    main()
