"""Launch the editor and exported Vehicles Workshop in a fresh scratch directory."""
from pathlib import Path
import json
import os
import re
import shutil
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def prepare(run):
    game = run / "game"
    shutil.copytree(ROOT / "projects/vehicle_v2_workshop", game)
    scene = game / "Scenes/workshop.judas"
    # No ground, original lane or alternate vehicles. Only the generated road
    # can support the workshop's original powered chassis and four wheels.
    keep = {1, 1000, *range(100, 200)}
    lift = os.environ.get("JUDAS_TEST_ROAD_LIFT")
    block = os.environ.get("JUDAS_TEST_ROAD_BLOCK")
    if block:
        keep.update((50,51,52))
        text = scene.read_text()
        tile = re.search(r"^object 50 .*?^end\n", text, re.M | re.S)[0]
        scene.write_text(text.replace(tile, "".join(
            tile.replace("object 50 ", f"object {50+i} ").replace("position 62 0 -25",f"position -10 -0.55 {z}")
            for i,z in enumerate((14,-50,-114)))))
        (run / "create.0.grade").write_text("50")
    elif lift or os.environ.get("JUDAS_TEST_ROAD_PAIR"):
        keep.update((50, 51))
        text = scene.read_text()
        tile = re.search(r"^object 50 .*?^end\n", text, re.M | re.S)[0]
        neighbour = tile.replace("object 50 ", "object 51 ").replace("off-road test", "second tile")
        scene.write_text(text.replace(tile, tile.replace("position 62 0 -25", "position -10 -0.55 14") +
                                      neighbour.replace("position 62 0 -25", "position -10 -0.55 -50")))
        if lift:
            scene.write_text(scene.read_text().replace("position -10 -0.55 ", "position -10 -1.4 "))
            (run / "create.0.lift").touch()
        else:
            (run / "create.0.grade").write_text("50 51")
    elif os.environ.get("JUDAS_TEST_ROAD_TERRAIN"):
        keep.add(50)
        scene.write_text(scene.read_text().replace("position 62 0 -25", "position -10 -0.55 -14"))
        (run / "create.0.grade").write_text("50")
    scene.write_text(re.sub(r"^object (\d+) .*?^end\n",
                            lambda m: m[0] if int(m[1]) in keep else "",
                            scene.read_text(), flags=re.M | re.S))
    (run / "create.0.road").write_text(
        "-14 0 21\n-14 0 5\n-15 0 -8\n-12 0 -23\n-7 0 -40\n1 0 -60\n12 0 -85\n")
    if block:
        # The authoring test protects the final bridge. Leave room for its approach.
        with (run / "create.0.road").open("a") as route:
            route.write("14 0 -115\n")
    if lift:
        (run / "create.0.road").write_text(
            "-14 -0.25 21\n-14 -0.25 5\n-14 -0.25 -8\n-12 -0.25 -23\n-7 -0.25 -40\n1 -0.25 -60\n")
    profiles = os.environ.get("JUDAS_TEST_ROAD_PROFILES")
    (run / "play.0.road-reopen").write_text("3" if profiles else "1")
    if profiles:
        (run / "create.0.profiles").write_text("56ba5e07836cb906d3e4a627b2a2d3b2\n")
    if os.environ.get("JUDAS_TEST_ROAD_NETWORK"):
        (run / "create.0.network").touch()
        (run / "create.0.road").write_text("-14 0 21\n-14 0 4.3\n")
        if os.environ.get("JUDAS_TEST_ROAD_RECONNECT"):
            (run / "create.0.reconnect").touch()
            (run / "play.0.road-reopen").write_text("11 5")
        else:
            (run / "play.0.road-reopen").write_text("9 4")
    scripts = game / "Assets/Scripts"
    layout = scripts / "layout.js"
    cars = json.loads(layout.read_text().split("=", 1)[1].strip().rstrip(";"))
    layout.write_text("export const vehicles=" + json.dumps(cars[:1]) + ";\n")
    # Supply the same pedal and steering commands to the real driver in both
    # processes. Never write pose, velocity, wheel contact or support forces.
    driver = scripts / "workshop.js"
    text = driver.read_text().replace("import {world,", "import {console,world,")
    text = text.replace("fixedUpdate(){", """fixedUpdate(){
        this.t=(this.t??0)+1;
        const car=world.entity('100'), pos=car.transform.position;
        if(this.t%15===0)console.log("ROAD "+JSON.stringify([this.t,pos.x,pos.y,pos.z,wheelsOf(car).filter(w=>w.wheel.state.contact).length]));""")
    text = text.replace("input.axis('vehicle_throttle')", "(this.t>30?.62:0)")
    text = text.replace("-input.axis('vehicle_steer')", "(pos.z < -5 && pos.z > -37 ? -.09 : 0)")
    if os.environ.get("JUDAS_TEST_ROAD_NETWORK"):
        text = text.replace("(pos.z < -5 && pos.z > -37 ? -.09 : 0)", "0")
        # Inspect the entire layout and the switch after the timed drive.
        text = text.replace("        const chosen=vehicles", """        if(this.t>465){this.hud.get('hud').visible=false;this.hud.get('telemetry').visible=false;return;}
        const chosen=vehicles""")
        text = text.replace("presentationUpdate(){chaseVehicle", """presentationUpdate(){
            if(this.t>465){
                const eye=this.t>486?{x:14,y:17,z:-48}:{x:-6,y:94,z:-24};
                world.setView({position:eye,rotation:{x:-.70710678,y:0,z:0,w:.70710678}},65,{near:.1,far:700});
                return;
            }
            chaseVehicle""")
    driver.write_text(text)
    for suffix in ["0.play", "0.drive", "0.resident", "0.capture", "1.quit"]:
        (run / ("play." + suffix)).touch()
    return game / "Vehicle_V2_Workshop.judasproj", scene


def samples(log):
    rows = [json.loads(line) for line in re.findall(r"ROAD (\[[^\n]+?\])", log)]
    drive = [row for row in rows if 15 <= row[0] <= 450]
    assert [p[0] for p in drive] == list(range(15, 451, 15)), rows
    assert all(p[4] == 4 and .65 < p[2] < .95 for p in drive), drive
    assert drive[-1][3] < -35, drive[-1]
    if os.environ.get("JUDAS_TEST_ROAD_NETWORK"):
        assert all(abs(p[1]+14)<.1 for p in drive)
    else:
        assert drive[-1][1] > -10, drive[-1]
    return drive


def main(build, run):
    run.mkdir()
    project, scene = prepare(run)
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", JUDAS_ENGINE_ROOT=str(ROOT),
               XDG_DATA_HOME=str(run / "data"), XDG_CONFIG_HOME=str(run / "config"),
               XDG_CACHE_HOME=str(run / "cache"), XDG_STATE_HOME=str(run / "state"))

    def launch(name, args, **extra):
        log = run / (name + ".log")
        err = run / (name + ".stderr")
        with log.open("w") as out, err.open("w") as diagnostics:
            subprocess.run(args, env=dict(env, **extra), cwd=ROOT, timeout=240,
                           stdout=out, stderr=diagnostics, check=True)
        return log.read_text() + "\n" + err.read_text()

    def editor(name):
        return launch(name, [build / "judas_editor", project],
                      JUDAS_EDITOR_AUTOTEST=str(run / name), JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES="1")

    author = editor("create")
    assert "[road] author PASS" in author
    shutil.copyfile(run / "create.0.saved.judas", scene)
    if (run / "create.0.lift").exists():
        assert "[road] lift Draft raised" in author, author
        assert not list((project.parent / "Authoring").glob("grade-*"))
        assert scene.read_text().count('terrain.asset "9ee34b6e47363c25384e6c54c60fdb58"') == 2
    if (run / "create.0.grade").exists():
        assert "[road] cursor placement PASS" in author, author
        assert "cut," in author and "filled" in author, author
        sources = project.parent / "Authoring"
        old = json.loads((sources / "offroad.judasterrain2").read_text())
        revisions = list(sources.glob("grade-*.judasterrain2"))
        block = os.environ.get("JUDAS_TEST_ROAD_BLOCK")
        if block or os.environ.get("JUDAS_TEST_ROAD_PAIR"):
            assert len(revisions) == (3 if block else 2)
            by_id = {f.stem.removeprefix("grade-"): json.loads(f.read_text()) for f in revisions}
            def heights(tile):
                owner = re.search(rf"^object {tile} .*?^end$", scene.read_text(), re.M | re.S)[0]
                return by_id[re.search(r'terrain.asset "([^"]+)"', owner)[1]]["heights"]
            north, south = heights(50), heights(51)
            assert north[:65] == south[-65:] and abs(north[29] - .47) < 1e-4
            assert north[:65] != old["heights"][:65]
            if block:
                assert south[:65] == heights(52)[-65:] and south[:65] != old["heights"][:65]
                # Compare the actual float32 samples, independent of JSON decimal spelling.
                def paint(source):
                    return b"".join(struct.pack("<4f", *row) for row in source["weights"])
                assert all(paint(data) == paint(old) for data in by_id.values())
            for h, x in ((north, 28), (south, 39)):
                assert abs(h[32*65+x] - .47) < 1e-4
                assert max(abs(h[i*65]-old["heights"][i*65]) for i in range(65)) < 1e-5
        else:
            assert len(revisions) == 1
        revised = heights(50) if block else json.loads(revisions[0].read_text())["heights"]
        diff = [b-a for a,b in zip(old["heights"], revised)]
        assert min(diff) < -.05 and max(diff) > .05
        assert max(abs(diff[i*65]) for i in range(65)) < 1e-5
        if not block and not os.environ.get("JUDAS_TEST_ROAD_PAIR"):
            assert abs(revised[26*65+28] - .47) < 1e-4
        print("Grade", min(diff), max(diff))
    if (run / "create.0.network").exists():
        graphs = project.parent / "Authoring/RoadNetworks"
        graph = json.loads(next(graphs.glob("*.json")).read_text())
        ports = {port["id"]: port for n in graph["nodes"] for port in n["ports"]}
        moved = (run / "create.0.reconnect").exists()
        if moved:
            assert "[road] reconnect PASS" in author
        for a,b in graph["joins"]:
            if moved:
                assert all(abs(x-y)<1e-4 for x,y in zip(ports[a]["position"],ports[b]["position"]))
                assert all(abs(x+y)<1e-4 for x,y in zip(ports[a]["out"],ports[b]["out"]))
                assert ports[a]["width"] == ports[b]["width"]
                continue
            assert ports[a]["position"] == ports[b]["position"]
            assert ports[a]["width"] == ports[b]["width"]
            assert all(x == -y for x,y in zip(ports[a]["out"],ports[b]["out"]))
        assert len(graph["nodes"]) == (11 if moved else 9) and len(graph["joins"]) == (5 if moved else 4), graph["joins"]
        assert sorted(len(n["movements"]) for n in graph["nodes"]) == ([2,2] if moved else []) + [2,2,2,2,2,4,6,12,12]
    play = editor("play")
    assert "[road] reopened" in play
    assert "finished 0" in play and "failed=0" in play and "diagnostics=0" in play
    expected = samples(play)
    launch("export", [build / "judas_export", "--native", project, run / "cooked"])
    moved = run / "relocated"
    (run / "cooked").rename(moved)
    (run / "game").rename(run / "source-away")
    for api in ("opengl", "vulkan"):
        for height in (720, 1080):
            name = f"{api}-{height}"
            route = run / (name + ".txt")
            width = height * 16 // 9
            route.write_text(f"FRAMES 231\nENTITY 100\nFRAME_SECONDS 0.033333333\nPRESENT_ALL\n"
                             f"EXPECT_VIEWPORT {width} {height} 30\nSCREENSHOT 175 {run}/{name}.png\n")
            if (run / "create.0.network").exists():
                route.write_text(route.read_text().replace("FRAMES 231", "FRAMES 254") +
                                 f"SCREENSHOT 240 {run}/{name}-network.png\n" +
                                 f"SCREENSHOT 251 {run}/{name}-switch.png\n")
            result = launch(name, [moved / "judas"], JUDAS_TEST_SCRIPT=str(route),
                            JUDAS_WINDOW_SIZE=f"{width}x{height}", JUDAS_GRAPHICS=api)
            actual = samples(result)
            assert all(abs(x-y) < 1e-4 for a,b in zip(actual,expected) for x,y in zip(a,b))
            print(name, actual[-1])


if __name__ == "__main__":
    main(*(Path(p).resolve() for p in sys.argv[1:]))
