"""Author a roundabout in the editor and drive two exported movements in native Play."""
import json
import math
import os
from pathlib import Path
import re
import subprocess
import sys
from typing import NamedTuple
from unittest.mock import patch

from test_road_editor import ROOT, prepare as prepare_editor

SAVE_FRAME = 132
FRAMES = 310
EXITS = {"east": (1, 0, "key:1"), "north": (0, -1, "key:2")}


class Sample(NamedTuple):
    tick: int
    route: str
    x: float
    y: float
    z: float
    forward_x: float
    forward_z: float
    speed: float
    steer: float
    contacts: int
    wheel_radius: float
    done: bool
    minimum_load: float


def install_drive(project, saved_scene):
    graph, = (project.parent / "Authoring/RoadNetworks").glob("*.json")
    circle, = [node for node in json.loads(graph.read_text())["nodes"] if node["layout"] == "Roundabout"]
    ports = circle["ports"]
    assert len(ports) == 4
    cx, cy, cz = [sum(p["position"][i] for p in ports) / 4 for i in range(3)]
    south, = [port for port in ports if port["out"] == [0, 0, 1]]
    assert len(circle["movements"]) == 12
    routes = {}
    for name, (dx, dz, _) in EXITS.items():
        exit_port, = [port for port in ports if port["out"] == [dx, 0, dz]]
        movement, = [m for m in circle["movements"] if (m["from"], m["to"]) == (south["id"], exit_port["id"])]
        assert movement["points"][0] == south["position"] and movement["points"][-1] == exit_port["position"]
        length, points = 0, []
        for i, point in enumerate(movement["points"]):
            if i:
                length += math.dist(movement["points"][i - 1], point)
            points.append({"x": point[0], "z": point[2], "s": length})
        routes[name] = {"out": exit_port["out"], "points": points}

    # Keep the author's mesh, materials, and collider together. With no
    # terrain or other roads, only this owner can support the original car.
    owner = circle["object"]
    keep = {1, 1000, *range(100, 200), int(owner)}
    scene = re.sub(r"^object (\d+) .*?^end\n", lambda m: m[0] if int(m[1]) in keep else "",
                   saved_scene.read_text(), flags=re.M | re.S)
    x, y, z = south["position"]
    assert scene.count("position -14 1 12\n") == 1
    scene = scene.replace("position -14 1 12\n", f"position {x} {y + 1} {z - 2}\n")
    scene = scene.replace("ui.enabled true", "ui.enabled false")
    (project.parent / "Scenes/workshop.judas").write_text(scene)

    # RoadJunction builds the inner edge one road width inside the 1.6× throat.
    island_radius = .6 * south["width"]
    data = {"owner": owner, "centre": dict(x=cx, y=cy, z=cz), "islandRadius": island_radius, "routes": routes}
    fixture = (ROOT / "tests/fixtures/roundabout-drive.js").read_text()
    declarations = "\n".join(f"const {key} = {json.dumps(value)};" for key, value in data.items())
    (project.parent / "Assets/Scripts/workshop.js").write_text(
        fixture.replace("// ROUNDABOUT_ROUTE_DATA", declarations))
    return cx, cy, cz, island_radius


def events(log, label):
    return [json.loads(row) for row in re.findall(rf"^JS: CIRCLE {label} (.+)$", log, re.M)]


def verify(log, route, geometry, fresh=None):
    cx, cy, cz, island_radius = geometry
    deck = events(log, "DECK")
    assert deck and all(abs(a - cy - .18) < .001 and abs(b - cy) < .001 for a, b in deck)
    restore = events(log, "RESTORE")
    saved_tick = 0
    if fresh is not None:
        state, = restore
        saved_tick = state["tick"]
        assert abs(saved_tick - 2 * SAVE_FRAME) <= 2 and state == {"tick": saved_tick, "route": route, "done": False}
        saved = next(row for row in fresh if row.tick == saved_tick)
        radius = math.hypot(saved.x - cx, saved.z - cz)
        assert 6 < radius < 9 and saved.x > cx + 4 and saved.z > cz + 2 and saved.speed > 4, saved
    else:
        assert not restore

    rows = [Sample(*row) for row in events(log, "DRIVE")]
    assert rows and [p.tick for p in rows] == list(range(max(30, saved_tick + 1), rows[-1].tick + 1))
    assert rows[-1].tick >= 2 * FRAMES - 2, rows[-1]
    assert all(p.route == route and .65 < p.y - cy < .9 for p in rows)
    # fixedUpdate observes the preceding physics solve. The restored pose is
    # available immediately, and the first new wheel query is visible one
    # callback later. Check all four tyres from that first solve onward.
    solved = rows[1:] if saved_tick else rows
    assert all(p.contacts == 4 for p in solved), next((p for p in solved if p.contacts != 4), None)
    moving = [p for p in solved if p.speed > 2]
    assert moving and all(p.minimum_load > 0 for p in moving), min(moving, key=lambda p: p.minimum_load, default=None)
    wheel_gap = min(p.wheel_radius - island_radius for p in solved)
    body_gap = min(math.hypot(p.x - cx, p.z - cz) - island_radius - math.hypot(.72, 1.35) for p in rows)
    assert wheel_gap > .5 and body_gap > .5, (wheel_gap, body_gap)
    assert max(math.hypot(b.x - a.x, b.z - a.z) for a, b in zip(rows, rows[1:])) < .12
    if fresh is None:
        approach = [p for p in rows if abs(p.x - cx) < .1 and p.z > cz + 12 and p.speed > 2]
        arc = [p for p in rows if p.x > cx + 4 and cz + 2 < p.z < cz + 6 and p.steer > .5]
        assert approach and arc and approach[-1].tick < arc[0].tick
    if route == "north":
        # Continue around the island past the east mouth without taking it.
        assert any(p.x > cx + 6 and p.z < cz - 3 and p.forward_x < -.3 for p in rows)
    dx, dz, _ = EXITS[route]
    departure = [p for p in rows if 12 < (p.x - cx) * dx + (p.z - cz) * dz < 16
                 and abs((p.x - cx) * dz - (p.z - cz) * dx) < 1.5
                 and p.forward_x * dx + p.forward_z * dz > .9 and p.speed > 2]
    assert len(departure) >= 15 and departure[-1].tick < rows[-1].tick, rows[-1]
    last = rows[-1]
    assert last.done and abs(last.speed) < .15
    assert 15 < (last.x - cx) * dx + (last.z - cz) * dz < 16.7
    if fresh is not None:
        positions = {p.tick: p for p in fresh}
        deviation = max(math.hypot(p.x - positions[p.tick].x, p.z - positions[p.tick].z)
                        for p in rows if p.tick in positions)
        assert deviation < .03, deviation
    print(f"{route} {rows[0].tick}..{last.tick} supported, clearances {wheel_gap:.3f} m tyres / "
          f"{body_gap:.3f} m body, minimum wheel load above 2 m/s {min(p.minimum_load for p in moving):.1f} N, "
          f"stopped at ({last.x:.3f}, {last.z:.3f})", flush=True)
    return rows


def check_capture(path, size):
    from PIL import Image

    with Image.open(path) as image:
        assert image.size == size
        colours = image.convert("RGB").resize((320, 180)).getcolors(320 * 180)
    assert sum(n for n, (r, g, b) in colours if g > 65 and g > 2 * r and b > 2 * r) > 100, path
    assert sum(n for n, (r, g, b) in colours if r > 100 and 0 <= r - b < 25 and abs(r - g) < 12) > 30, path


def check_crossbar(paths):
    """Track the white centre line through a moving, nearly horizontal arm."""
    from PIL import Image

    energy = []
    for path in paths:
        with Image.open(path) as image:
            scale = image.height / 720
            # On this approach the sky is dark blue, the deck neutral grey.
            # Locate its edges independently of the paint in each column.
            patch = image.crop(tuple(round(v * scale) for v in (244, 212, 280, 330))).convert("RGB")
        values = []
        for x in range(patch.width):
            column = [patch.getpixel((x, y))[0] for y in range(patch.height)]
            road = [i for i, r in enumerate(column) if r > 40]
            assert road and road[-1] - road[0] > 20, path
            middle = [max(0, column[i] - 59) for i in road
                      if .25 < (i - road[0]) / (road[-1] - road[0]) < .65]
            values.append(sum(middle) / scale)
        energy.append(sum(values) / len(values))
    assert min(energy) > 10, (paths[0], energy)
    assert max(abs(a - b) for a, b in zip(energy, energy[1:])) < 45, (paths[0], energy)


def main(build, run):
    run.mkdir()
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", JUDAS_ENGINE_ROOT=str(ROOT),
               XDG_DATA_HOME=str(run / "data"), XDG_CONFIG_HOME=str(run / "config"),
               XDG_STATE_HOME=str(run / "state"), XDG_CACHE_HOME=str(run / "cache"))

    def launch(name, args, **options):
        log = run / (name + ".log")
        with log.open("w") as output:
            subprocess.run(args, env=dict(env, **options), cwd=ROOT, stdout=output,
                           stderr=subprocess.STDOUT, check=True, timeout=240)
        text = log.read_text()
        if "JUDAS_GRAPHICS" in options:
            marker = "created Vulkan device" if options["JUDAS_GRAPHICS"] == "vulkan" else "created OpenGL"
            assert "[Graphics] " + marker in text, (name, marker)
        return text

    with patch.dict(os.environ, JUDAS_TEST_ROAD_NETWORK="1"):
        project, _ = prepare_editor(run)
    author = launch("create", [build / "judas_editor", project], JUDAS_GRAPHICS="opengl",
                    JUDAS_EDITOR_AUTOTEST=str(run / "create"), JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES="1")
    assert "[road] author PASS" in author
    geometry = install_drive(project, run / "create.0.saved.judas")
    cooked, game = run / "cooked", run / "relocated"
    launch("export", [build / "judas_export", "--native", project, cooked])
    cooked.rename(game)
    project.parent.rename(run / "source-away")
    baseline = {}
    for api in ("opengl", "vulkan"):
        for width, height in ((1280, 720), (1920, 1080)):
            for route, (_, _, key) in EXITS.items():
                slot = f"test-circle-{api}-{height}-{route}"
                fresh = None
                for cold in (False, True):
                    name = slot.removeprefix("test-") + ("-cold" if cold else "")
                    commands = run / (name + ".txt")
                    capture = run / (name + ".png")
                    save = f"CONTROL {key} 1 3 5\nSAVE_SLOT {slot} {SAVE_FRAME}\n"
                    frame, count = (2, FRAMES - SAVE_FRAME + 4) if cold else (SAVE_FRAME, FRAMES)
                    if cold:
                        save = f"LOAD_SLOT {slot} 2\n"
                    samples = {i: run / f"{name}-approach-{i}.png" for i in range(33, 54)} if (
                        not cold and route == "north") else {}
                    approach = "".join(f"SCREENSHOT {i} {path}\n" for i, path in samples.items())
                    commands.write_text(f"FRAMES {count}\nFRAME_SECONDS 0.033333333\nENTITY 100\nLOG_EVERY 0\n"
                                        f"{save}WAIT_SERVICES save 30000 {frame}\n"
                                        f"EXPECT_VIEWPORT {width} {height} 30\n{approach}"
                                        f"SCREENSHOT {frame + 5} {capture}\n"
                                        f"SCREENSHOT {count - 2} {run / (name + '-exit.png')}\n")
                    log = launch(name, [game / "judas"], JUDAS_ENGINE_ROOT=str(game / "engine"),
                                 JUDAS_TEST_SCRIPT=str(commands), JUDAS_WINDOW_SIZE=f"{width}x{height}",
                                 JUDAS_GRAPHICS=api)
                    if samples:
                        check_crossbar(list(samples.values()))
                    check_capture(capture, (width, height))
                    print(name, flush=True)
                    rows = verify(log, route, geometry, fresh)
                    if not cold:
                        if route in baseline:
                            assert rows == baseline[route], name
                        baseline[route] = fresh = rows


if __name__ == "__main__":
    main(*(Path(argument).resolve() for argument in sys.argv[1:]))
