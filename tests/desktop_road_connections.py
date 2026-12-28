"""Editor road magnets, applied network, grade ownership and actual four-wheel drive."""
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys

from test_road_editor import ROOT, prepare


def check(build, directory, renderer, size, *, author_only=False, export=False):
    directory.mkdir(parents=True)
    os.environ["JUDAS_TEST_ROAD_PAIR"] = "1"
    project, scene = prepare(directory)
    # Workshop's source fixture uses a box for the uncooked landscape.
    # Give it the same visible native terrain used by the landscape Inspector.
    assets = project.parent/"Assets/Terrain"
    subprocess.run([build/"judas_terrain_author","v2-native",project.parent/"Authoring/offroad.judasterrain2",
                    assets/"offroad.judasmodel"],check=True)
    for ext in ("judasmodel","preview.tga"):
        meta = (ROOT/"projects/terrain_v2_workshop/Assets/terrain"/("highlands."+ext+".judasmeta")).read_text()
        (assets/("offroad."+ext+".judasmeta")).write_text(meta.replace("highlands.", "offroad."))
    def visible(tile):
        return tile[0].replace('render box','render mesh').replace('mesh-asset ""','mesh-asset "8a220000000000000000000000000002"').replace(
            'texture-asset ""','texture-asset "8a22000000000000000000000000000d"')
    scene.write_text(re.sub(r"^object 5[01] .*?^end$", visible,scene.read_text(),flags=re.M|re.S))
    env = dict(os.environ, JUDAS_ENGINE_ROOT=str(ROOT), SDL_AUDIODRIVER="dummy",
               JUDAS_GRAPHICS=renderer, JUDAS_WINDOW_SIZE=size)
    if renderer=="vulkan":
        env["JUDAS_TEST_DRAG_END"]="1"
    if size == "1920x1080":
        env["JUDAS_EDITOR_AUTOTEST_1080"] = "1"
    for key in ["DATA", "CONFIG", "STATE", "CACHE"]:
        env[f"XDG_{key}_HOME"] = str(directory / key)

    def run(label, args, **extra):
        log = directory / (label + ".log")
        with log.open("w") as f, log.with_suffix(".err").open("w") as e:
            subprocess.run(args, cwd=ROOT, env=dict(env, **extra), stdout=f, stderr=e, timeout=180, check=True)
        return log.read_text()+log.with_suffix(".err").read_text()

    editor = [build/"judas_editor", project]
    edit = run("edit", editor, JUDAS_EDITOR_AUTOTEST=str(directory/"edit"),
               JUDAS_EDITOR_AUTOTEST_COMMANDS="terrain-join")
    assert ("renderer=Vulkan" in edit) == (renderer == "vulkan") and "[drawable] "+size in edit
    assert "FAIL" not in edit and "saved road network: PASS" in edit, directory
    if author_only:
        return
    graph, = list((project.parent/"Authoring/RoadNetworks").glob("*.json"))
    data = json.loads(graph.read_text())
    assert len(data["nodes"]) == 6 and len(data["joins"]) == 4
    ports = {p["id"]: (p,n["object"]) for n in data["nodes"] for p in n["ports"]}
    probes = []
    for a,b in data["joins"]:
        p,pa = ports[a]
        q,pb = ports[b]
        assert pa != pb and max(abs(x-y) for x,y in zip(p["position"],q["position"])) < .0001
        assert sum(x*y for x,y in zip(p["out"],q["out"])) < -.99999
        x,_,z = p["position"]
        u,_,v = p["out"]
        for d in [-.25,-.01,.01,.25]:
            for lateral in [-3,0,3]:
                probes.append([x+u*d-v*lateral, z+v*d+u*lateral,int(pa if d<0 else pb)])
    names = re.findall(r'terrain.asset "([^"]+)"',scene.read_text())
    assert len(names)==2 and "9ee34b6e47363c25384e6c54c60fdb58" not in names
    def bed(k):
        return json.loads((project.parent/f"Authoring/grade-{k}.judasterrain2").read_text())
    north,south = map(bed,names)
    assert north["heights"][:65] == south["heights"][-65:]
    assert abs(north["heights"][28]-.47)<1e-4
    original = json.loads((project.parent/"Authoring/offroad.judasterrain2").read_text())
    for tile in (north,south):
        assert any(a>b for a,b in zip(tile["heights"],original["heights"]))
        assert any(a<b for a,b in zip(tile["heights"],original["heights"]))
        assert len(tile["weights"])==len(original["weights"]) and all(
            struct.pack("<4f",*a)==struct.pack("<4f",*b) for a,b in zip(tile["weights"],original["weights"]))
    driver = project.parent/"Assets/Scripts/workshop.js"
    text = driver.read_text().replace("import {console,world,", "import {console,physics,world,")
    text = text.replace("(pos.z < -5 && pos.z > -37 ? -.09 : 0)", "0")
    text = text.replace("if(this.t%15===0)", """if(this.t===1){
        const checks=[];
        for(const point of """+json.dumps(probes)+"""){
            const hit=physics.raycast({x:point[0],y:5,z:point[1]},{x:0,y:-1,z:0},10);
            checks.push(hit?[Number(hit.entity.id),hit.point.y]:[0,99]);
        }
        console.log("MOUTHS "+JSON.stringify(checks));
    }
    if(this.t<=450)""")
    driver.write_text(text)
    (directory/"play.0.road-reopen").write_text("6 5")

    def verify(text):
        hits = json.loads(re.search(r"MOUTHS (\[.*\])", text)[1])
        assert len(hits)==48
        for (x,z,owner),(actual,h) in zip(probes,hits):
            assert owner==actual and abs(h)<.0001, (owner,actual,x,z,h)
        ticks = [json.loads(row) for row in re.findall(r"ROAD (\[.*?\])",text)]
        moving = [q for q in ticks if 30<q[0]<=450]
        assert [q[0] for q in moving]==list(range(31,451))
        assert all(q[4]==4 and .65<q[2]<.95 for q in moving), [q for q in moving if q[4]<4][:5]
        assert moving[0][3]>10 and moving[-1][3]<-35 and all(abs(q[1]+14)<.1 for q in moving)
        return moving

    play = run("play", editor,JUDAS_EDITOR_AUTOTEST=str(directory/"play"),JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES="1")
    assert "reopened 6 of 6" in play and "reopened links 5 of 5" in play and "failed=0" in play
    baseline = verify(play)
    print(renderer,size,"Editor Play",baseline[-1],"48 deck probes, 420 four-contact ticks",flush=True)
    if export:
        run("export",[build/"judas_export","--native",project,directory/"cooked"])
        moved=directory/"relocated"
        (directory/"cooked").rename(moved)
        project.parent.rename(directory/"source-away")
        for api in ("opengl","vulkan"):
            for w,h in ((1280,720),(1920,1080)):
                tag = f"{api}-{h}"
                route = directory/(tag+".txt")
                route.write_text(f"FRAMES 231\nFRAME_SECONDS 0.033333333\nPRESENT_ALL\nENTITY 100\n"
                                 f"EXPECT_VIEWPORT {w} {h} 30\nSCREENSHOT 120 {directory}/{tag}.png\n")
                actual=verify(run(tag,[moved/"judas"],JUDAS_TEST_SCRIPT=str(route),
                                  JUDAS_GRAPHICS=api,JUDAS_WINDOW_SIZE=f"{w}x{h}"))
                assert all(abs(x-y)<.0001 for a,b in zip(actual,baseline) for x,y in zip(a,b))
                print(api,w,h,"relocated",actual[-1],flush=True)


if __name__ == "__main__":
    build,root=map(Path,sys.argv[1:])
    for api in ("opengl","vulkan"):
        for size in ("1280x720","1920x1080"):
            check(build.resolve(),(root/(api+size)).resolve(),api,size,
                  export=api=="opengl" and size=="1280x720")
