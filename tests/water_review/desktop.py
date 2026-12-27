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


ROOT = Path(__file__).resolve().parents[2]
CELLS = [(api, size) for api in ("opengl", "vulkan") for size in ("1280x720", "1920x1080")]


def run(out, name, command, env=None, cwd=ROOT):
    out.mkdir(exist_ok=True, parents=True)
    config = {**os.environ, "SDL_AUDIODRIVER": "dummy", "JUDAS_ENGINE_ROOT": str(ROOT),
              **(env or {})}
    log = out / (name + ".log")
    with log.open("w") as stream:
        subprocess.run(command, cwd=cwd, env=config, stdout=stream, stderr=subprocess.STDOUT,
                       timeout=240, check=True)
    data = log.read_text()
    assert "Grid water paused" not in data and "Script error" not in data, log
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


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("build", type=Path)
    p.add_argument("output", type=Path)
    p.add_argument("--part", choices=("all", "prepare", "play"), default="all")
    p.add_argument("--cell", choices=[api + size for api, size in CELLS],
                   help="Run one renderer and resolution from a previously prepared export.")
    args = p.parse_args()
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
        for api, size in CELLS:
            data = editor(build, out / (api + size), project, api, size)
            assert "JS: BEACH " in data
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
                beach(game, out / (api + size), api, size)
    finally:
        (out / "offline").rename(project.parent)


if __name__ == "__main__":
    main()
