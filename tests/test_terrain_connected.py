"""Five public gameplay dabs on four terrain owners, then walk and cold restore."""
from functools import partial
import json
from pathlib import Path
import re
import struct
import subprocess
import sys

from test_terrain_pair import ROOT, main, prepare as pair_fixture


def prepare(out, build):
    project = pair_fixture(out)
    scene = project.parent / "Scenes/stillwater.judas"
    text = scene.read_text().replace("position 0 1.3 5", "position 1.5 1.3 5")
    for owner, z in [(50, 32), (51, -32)]:
        tile = re.search(rf"^object {owner} .*?^end\n", text, re.M | re.S)[0]
        left = tile.replace(f"object {owner} ", f"object {owner + 2} ")
        text = text.replace(tile, tile.replace("position 0 ", "position 32 ") +
                            left.replace("position 0 ", "position -32 "))
        assert f"position -32 0.3 {z}" in text
    scene.write_text(text)
    # The stock test pair matches along Z only. Author one flat base with
    # named paint so each cold ray can check the actual contact material.
    source = project.parent / "Authoring/offroad.judasterrain2"
    source.parent.mkdir(exist_ok=True)
    data = json.loads((ROOT / "projects/vehicle_v2_workshop/Authoring" / source.name).read_text())
    data["heights"] = [0] * len(data["heights"])
    data["layerSurfaces"] = ["soil", "grass", "rock", "sand"]
    data["layerColours"][2] = [.8, .45, .2]
    source.write_text(json.dumps(data))
    subprocess.run([build / "judas_terrain_author", "v2-pack", source,
                    project.parent / "Assets/Terrain/offroad.judasterrain"], check=True)
    player = project.parent / "Assets/scripts/player.js"
    script = player.read_text().replace("TERRAIN / PAIRED DABS", "TERRAIN / CONNECTED CORNER")
    script = script.replace("WASD + mouse: explore | Space: jump / swim up | Q: dive",
                            "Four landscapes meet at the orange patch.")
    script = script.replace("Watch the ground change and cross the join. Escape: pause | R: restart",
                            "Auto walk, then overhead view. R restarts.")
    script = script[:script.index("  const ray=z=>")] + """
  const ray=(x,z,ignored=[])=>physics.raycast({x,y:8,z},{x:0,y:-1,z:0},20,
                                             {ignored:[this.entity,...ignored]});
  const ids=['50','51','52','53'];
  const mid=ray(0,0);
  const hit=mid.entity.terrain;
  const opts={kind:'raise',radius:4,strength:1,connected:true};
  if(t===10){
   const other=mid.entityId==='50'?ray(-12,-12):ray(12,12);
   let rejected=0;
   for(const bad of [{...opts,connected:1},{...opts,neighbour:other.entityId}]){
    try{hit.surfaceBrush(mid.point,bad);}catch(e){if(e instanceof TypeError)rejected++;}
   }
   if(rejected!==2 || !other.entity.terrain.surfaceBrush(other.point,{kind:'paint',layer:1,radius:2}) ||
      hit.surfaceBrush(mid.point,opts)!==false || hit.state.busy)throw Error('connected controls');
   console.log('NONSEED BUSY');
  }
  const states=ids.map(id=>world.entity(id).terrain.state);
  if(t>10 && !states.some(s=>s.busy)){
   if(states.some(s=>s.error))throw Error('failed terrain publication');
   const seam=ids.map(id=>ray(0,0,ids.filter(k=>k!==id).map(k=>world.entity(k))));
   if(seam.some((s,i)=>s.entityId!==ids[i] || Math.abs(s.point.y-mid.point.y)>.001 ||
                       s.surface!==mid.surface))throw Error('inconsistent physical seam');
   if(this.state.pending){
    this.state.pending=false;
    console.log('CORNER '+JSON.stringify([this.state.done,mid.point.y,mid.surface]));
   }
   const i=this.state.done??0;
   if(i<5){
    const brush={...opts,kind:['raise','lower','flatten','smooth','paint'][i],
                 strength:i===1 ? .25 : 1,height:.2,layer:2};
    if(!hit.surfaceBrush(mid.point,brush) || !ids.every(id=>world.entity(id).terrain.state.busy) ||
       Math.abs(ray(0,0).point.y-mid.point.y)>.001)throw Error('partial queue');
    this.state.done=i+1;this.state.pending=true;
   }else if(t%5===0){
    console.log('CROSS '+JSON.stringify([t,pose.position.z,state.supported,state.supportEntityId,
                                        mid.point.y,mid.surface]));
   }
  }
""" + script[script.index("  motor.velocity=velocity;"):]
    player.write_text(script)
    return project


def verify(log, cold=False):
    def records(label):
        return [json.loads(row) for row in re.findall(label + r" (\[[^\n]*?\])", log)]

    dabs = records("CORNER")
    if cold:
        assert "RESTORED 5" in log and not dabs and "NONSEED BUSY" not in log
    else:
        assert "NONSEED BUSY" in log and [r[0] for r in dabs] == [1, 2, 3, 4, 5], dabs
        assert all(abs(r[1] - h) < .001 for r, h in zip(dabs, (1.3, 1.05, .5))), dabs
        assert dabs[2][1] != dabs[3][1] == dabs[4][1], dabs
        assert [r[2] for r in dabs] == ["soil"] * 4 + ["rock"], dabs
    walk = [r for r in records("CROSS") if 155 <= r[0] <= 315]
    assert [r[0] for r in walk] == list(range(155, 316, 5)), walk
    assert walk[0][1] > 4 and walk[-1][1] < -3, walk
    assert walk[0][3] == "50" and walk[-1][3] == "51", walk
    assert all(r[2] and r[3] in ("50", "51") and r[5] == "rock" for r in walk), walk
    assert all(abs(r[4] - walk[0][4]) < .001 for r in walk)
    return walk[0][4:]


if __name__ == "__main__":
    build, out = [Path(arg).resolve() for arg in sys.argv[1:]]
    main(build, out, prepare=partial(prepare, build=build), verify=verify, save_frame=65, cold_all=True)
    for api in ("opengl", "vulkan"):
        for width, height in ((1280, 720), (1920, 1080)):
            for prefix in ("editor-", "", "cold-"):
                name = f"{prefix}{api}{width}x{height}"
                data = (out / (name + ".stderr")).read_text()
                assert ("created Vulkan device" if api == "vulkan" else "created OpenGL") in data, name
                assert "Script error" not in data, name
                image = out / (name + (".0.png" if prefix == "editor-" else "-90.png"))
                assert struct.unpack(">II", image.read_bytes()[16:24]) == (width, height), name
