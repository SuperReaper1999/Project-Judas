"""Native Stillwater swimmer on a disposable Terrain V2 Water Brush lake."""
from pathlib import Path
import json
import os
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def prepare(run):
    game = run / "game"
    shutil.copytree(ROOT / "projects/basic_water_lab", game)
    tile = ROOT / "projects/vehicle_v2_workshop"
    shutil.copytree(tile / "Assets/Terrain", game / "Assets/Terrain")
    terrain = re.search(r"^object 50 .*?^end\n", (tile / "Scenes/workshop.judas").read_text(), re.M | re.S)[0]
    scene = game / "Scenes/stillwater.judas"
    text = re.sub(r"^object (\d+) .*?^end\n", lambda m: m[0] if int(m[1]) in {1,64} else "",
                  scene.read_text(), flags=re.M | re.S)
    scene.write_text(text.replace("position 0 1.05 9", "position 2 2 12") +
                     terrain.replace("position 62 0 -25", "position 0 0.3 0"))
    player = game / "Assets/scripts/player.js"
    # Drive the existing character through its ordinary input decisions.
    text = player.read_text().replace("import {input,", "import {console,input,")
    text = text.replace("input.axis('move_y')", "(this.tick>30 && this.tick<=215?1:0)")
    text = text.replace("input.axis('move_z')", "(this.tick>220 && this.tick<330?-1:0)")
    text = text.replace("input.held('jump')", "(this.tick>=330 && this.tick<405)")
    text = text.replace("fixedUpdate(dt){", """fixedUpdate(dt){
  this.tick=(this.tick??0)+1;""")
    text = text.replace("this.immersion=water.immersion;", """this.immersion=water.immersion;
  if(this.tick%15===0)console.log("LAKE "+JSON.stringify([this.tick,pose.position.x,pose.position.y,pose.position.z,this.immersion,state.supported]));
  if(this.tick===60){
   const wet=world.fluidSample({x:2,y:-1,z:0},up,.01,.02,right);
   const dry=world.fluidSample({x:-13,y:-1,z:0},up,.01,.02,right);
   const corner=world.fluidSample({x:10,y:-1,z:7},up,.01,.02,right);
   const below=world.fluidSample({x:2,y:-3,z:0},up,.01,.02,right);
   console.log("BOUNDARY "+JSON.stringify([wet.immersion,dry.immersion,corner.immersion,below.immersion]));
  }""")
    text = text.replace("presentationUpdate(){this.camera", """presentationUpdate(){
  if(this.tick>465){world.setView({position:{x:2,y:28,z:0},rotation:{x:-.70710678,y:0,z:0,w:.70710678}},65);return;}
  this.camera""")
    player.write_text(text)
    return game / "basic_water_lab.judasproj", scene


def samples(log):
    drive = [json.loads(row) for row in re.findall(r"LAKE (\[[^\n]+?\])", log)]
    drive = [row for row in drive if row[0]<=450]
    assert [r[0] for r in drive] == list(range(15,451,15)), drive
    assert "BOUNDARY [1,0,0,0]" in log, log[-1000:]
    by_tick = {r[0]: r for r in drive}
    assert by_tick[30][4:] == [0, True]
    assert 0 < by_tick[120][4] < 1
    for tick in (225, 300, 330):
        assert by_tick[tick][4:] == [1, True] and abs(by_tick[tick][2]+1.58)<.02
    assert by_tick[390][2]>0 and 0<by_tick[390][4]<1 and not by_tick[390][5]
    return drive


def check_bed(run):
    folder = run / "game/Authoring"
    base, = (folder / "Lakes").glob("*.base")
    original = json.loads(base.read_text())["heights"]

    def heights(action):
        scene = (run / (action+".0.saved.judas")).read_text()
        asset = re.search(r'terrain.asset "([a-f0-9]+)"', scene)[1]
        return json.loads((folder / f"lake-{asset}.judasterrain2").read_text())["heights"]

    old, new = heights("new"), heights("edit")
    assert len(old)==len(new)==len(original)==65*65
    assert abs(old[32*65+18]+.3+3.75)<.001
    assert abs(new[32*65+34]+.3+2.5)<.001
    assert abs(new[40*65+34]+.3)<.001
    restored = 0
    for i, value in enumerate(original):
        if abs(i%65-34)>12 or abs(i//65-32)>11:
            assert new[i]==value, i
            restored += old[i]!=value
    assert restored>100
    print("Recovered samples outside expanded bounds", restored)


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

    for action in ["new","edit"]:
        (run / (action+".0.lake-"+action)).touch()
        log=editor(action)
        assert "[lake] PASS" in log,log[-500:]
        shutil.copyfile(run / (action+".0.saved.judas"),scene)
        print(action,"saved")
    check_bed(run)
    for suffix in ["0.play","0.drive","0.lake-check","0.resident","0.capture","1.quit"]:
        (run / ("play."+suffix)).touch()
    play=editor("play")
    assert "finished 0" in play and "diagnostics=0" in play
    expected=samples(play)
    print(expected)
    launch("export",[build/"judas_export","--native",project,run/"cooked"])
    moved=run/"relocated"
    (run/"cooked").rename(moved)
    (run/"game").rename(run/"source-away")
    for api in ("opengl","vulkan"):
        name=api
        route=run/(name+".txt")
        route.write_text("FRAMES 242\nENTITY 64\nFRAME_SECONDS 0.033333333\nPRESENT_ALL\n"
                         "EXPECT_VIEWPORT 1280 720 30\n"+
                         "".join(f"SCREENSHOT {i} {run}/{name}-{i}.png\n" for i in [24,88,156,220,240]))
        log=launch(name,[moved/"judas"],JUDAS_TEST_SCRIPT=str(route),JUDAS_WINDOW_SIZE="1280x720",JUDAS_GRAPHICS=api)
        actual=samples(log)
        assert all(abs(a-b)<.0001 for p,q in zip(actual,expected) for a,b in zip(p,q))
        print(name,actual[-1])


if __name__=="__main__":
    main(*(Path(p).resolve() for p in sys.argv[1:]))
