"""Basic Water with no authored lake. Run through workspace_storage.py run."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

from test_runtime_road import ROOT, assets


def prepare(out):
    game=out/'game'
    shutil.copytree(ROOT/'projects/basic_water_lab',game)
    scene=game/'Scenes/stillwater.judas'
    text=re.sub(r'^object 2 .*?^end\n','',scene.read_text(),flags=re.M|re.S)
    assert 'water.basic' not in text
    scene.write_text(text.replace('position 0 1.05 9','position -2 -1 0'))
    # Spawn an empty transform. No water, geometry or collider in the prefab.
    prefab=game/'Assets/lake.judasprefab'
    skeleton=json.loads((ROOT/'projects/physics_stress_lab/Assets/prefabs/box.judasprefab').read_text())
    obj=skeleton['data']['objects'][0]
    obj['name']='Waterline'
    obj['fields']={key:obj['fields'][key] for key in ['position','rotation','scale']}
    prefab.write_text(json.dumps(skeleton))
    Path(str(prefab)+'.judasmeta').write_text(
        'JudasAssetMeta 1\nid "70884054556b40e4bf7bd7d01346c2c0"\ntype prefab\nsource "Runtime lake test"\n')
    player=game/'Assets/scripts/player.js'
    text=player.read_text().replace('import {input','import {console,input')
    text=text.replace('restore(){this.start();}', '''restore(){this.start();console.log("RESTORED "+this.state.tick);}''')
    text=text.replace('presentationUpdate(){this.camera(this.entity.presentedTransform);}', '''presentationUpdate(){
  if(this.state.tick<=85)world.setView({position:{x:0,y:17,z:0},rotation:{x:-.70710678,y:0,z:0,w:.70710678}},62);
  else this.camera(this.entity.presentedTransform);
 }''')
    text=text.replace('  const heading=', '''  const t=this.state.tick=(this.state.tick??0)+1;
  if(t===1)this.state.lake=world.spawnPrefab("70884054556b40e4bf7bd7d01346c2c0").id;
  const lake=world.entity(this.state.lake);
  const full={halfExtents:{x:7,y:3.2,z:6},waveAmplitude:0};
  const small={halfExtents:{x:1,y:3.2,z:3}};
  if(t===10){
   if(lake.basicWater!==null || lake.setBasicWater(full) || lake.removeBasicWater())throw Error("absent");
   let rejected=0;
   for(const bad of [{},{halfExtents:{x:-1,y:1,z:1}},{halfExtents:{x:2,y:1,z:3},opacity:2}]){
    try{lake.createBasicWater(bad);}catch(e){rejected++;}
   }
   if(rejected!==3 || lake.basicWater!==null)throw Error("invalid create");
  }
  if(t===20 || t===80){
   if(!lake.createBasicWater(full) || lake.createBasicWater(small))throw Error("create");
  }
  if(t===40 || t===220){
   if(!lake.setBasicWater(small))throw Error("shrink");
  }
  if(t===60 && (!lake.removeBasicWater() || lake.removeBasicWater()))throw Error("remove");
  if(t===90){
   let rejected=false;
   try{lake.setBasicWater({halfExtents:small.halfExtents,density:-1});}catch(e){rejected=true;}
   if(!rejected || lake.basicWater.density!==1000)throw Error("invalid edit");
  }
  if(t===280 && !lake.setBasicWater(full))throw Error("expand");
  const h=lake.basicWater?.halfExtents;
  const extent=t<20 || (t>=60 && t<80)?0:((t>=40 && t<60)||(t>=220 && t<280)?1:7);
  if((h?.x??0)!==extent)throw Error("lifecycle");
  const wet=(x,y,z)=>world.fluidSample({x,y,z},up,0,.01,{x:1,y:0,z:0}).immersion;
  if(wet(0,-1,0)!==(extent?1:0)||wet(-2,-1,0)!==(extent===7?1:0)||
     wet(0,-1,4)!==(extent===7?1:0)||wet(0,-3.3,0)||wet(0,.1,0)||wet(7.1,-1,0))
    throw Error("lake bounds");
  const heading=''')
    text=text.replace('  if(water.immersion>0){','''  if(t%10===0)console.log("LAKE "+JSON.stringify([t,this.state.lake,extent,water.immersion,pose.position.y,state.supported]));
  if(water.immersion>0){''').replace("(input.held('jump')?1:0)","((t>=100 && t<140)||(t>=290 && t<330)||input.held('jump')?1:0)")
    player.write_text(text)
    return game/'basic_water_lab.judasproj'


def verify(log,cold=False):
    tick=0
    if cold:
        tick=int(re.search(r'RESTORED (\d+)',log)[1])
        assert 100<=tick<=120
    rows=[json.loads(line) for line in re.findall(r'LAKE (\[[^\n]+?\])',log)]
    rows=[r for r in rows if tick<r[0]<=380]
    assert [r[0] for r in rows]==list(range((tick//10+1)*10,381,10)),rows[-3:]
    assert len({r[1] for r in rows})==1
    if not cold:
        assert [r[2] for r in rows[:8]]==[0,7,7,1,1,0,0,7]
    assert all(r[3]==0 for r in rows if r[2]!=7)
    assert any(r[3]>0 and not r[5] for r in rows if 120<=r[0]<220)
    assert any(r[5] for r in rows if 230<=r[0]<280)
    assert any(r[3]>0 and not r[5] and r[4]>-2 for r in rows if 290<=r[0]<=380)
    return rows


def check_surface(out,name):
    # Identical overhead view with no visible swimmer. Sample the middle
    # and a point 3 m to its right, outside the reduced lake.
    from PIL import Image
    def pixel(frame,x):
        with Image.open(out/f'{name}-{frame}.png') as image:
            w,h=image.size
            return image.getpixel((int(w/2+h*x/20.4),int(h*.43)))[:3]
    def delta(a,b):
        return max(abs(i-j) for i,j in zip(a,b))
    for x in [0,3]:
        dry,full,small,gone=[pixel(frame,x) for frame in [5,15,25,35]]
        assert delta(dry,full)>8 and delta(dry,gone)<=2,(name,x,dry,full,small,gone)
        assert (delta(dry,small)>8 if x==0 else delta(dry,small)<=2),(name,x,dry,small)


def main(build,out):
    out.mkdir()
    project=prepare(out)
    before=assets(project)
    env=dict(os.environ,SDL_AUDIODRIVER='dummy',XDG_DATA_HOME=str(out/'data'),
             XDG_CONFIG_HOME=str(out/'config'),XDG_CACHE_HOME=str(out/'cache'),XDG_STATE_HOME=str(out/'state'))
    def launch(name,args,**extra):
        path=out/(name+'.log')
        with path.open('w') as log, path.with_suffix('.stderr').open('w') as errors:
            subprocess.run(args,env=dict(env,**extra),cwd=ROOT,timeout=180,check=True,
                           stdout=log,stderr=errors)
        return path.read_text()+'\n'+path.with_suffix('.stderr').read_text()
    cases=[(api,size) for api in ('opengl','vulkan') for size in ('1280x720','1920x1080')]
    baseline=None
    for api,size in cases:
        name='editor-'+api+size
        for suffix in ['0.play','0.drive','0.resident','0.capture','1.quit']:
            (out/(name+'.'+suffix)).touch()
        extra={'JUDAS_EDITOR_AUTOTEST_1080':'1'} if size=='1920x1080' else {}
        log=launch(name,[build/'judas_editor',project],JUDAS_EDITOR_AUTOTEST=str(out/name),
                   JUDAS_EDITOR_AUTOTEST_PLAY_SIZE='1',JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1',
                   JUDAS_GRAPHICS=api,**extra)
        assert 'finished 0' in log and 'diagnostics=0' in log
        rows=verify(log)
        if baseline is None:baseline=rows
        assert rows==baseline[-len(rows):],(rows[-1],baseline[-1])
    launch('export',[build/'judas_export','--native',project,out/'package'])
    game=out/'relocated'
    (out/'package').rename(game)
    assert before==assets(project)
    project.parent.rename(out/'source-away')
    for api,size in cases:
        for cold in [False,True]:
            name=('cold-' if cold else '')+api+size
            route=out/(name+'.txt')
            commands=(f'LOAD_SLOT test-lake-{api}-{size} 2\nWAIT_SERVICES save 30000 2\n' if cold else
                      f'SAVE_SLOT test-lake-{api}-{size} 55\nWAIT_SERVICES save 30000 55\n')
            route.write_text('FRAMES 201\nENTITY 64\nFRAME_SECONDS 0.033333333\nPRESENT_ALL\n'+commands+
                             'EXPECT_VIEWPORT '+size.replace('x',' ')+' 30\n'+
                             ''.join(f'SCREENSHOT {i} {out}/{name}-{i}.png\n' for i in [5,15,25,35,90,175]))
            log=launch(name,[game/'judas'],JUDAS_ENGINE_ROOT=str(game/'engine'),JUDAS_TEST_SCRIPT=str(route),
                       JUDAS_WINDOW_SIZE=size,JUDAS_GRAPHICS=api)
            rows=verify(log,cold)
            assert rows==baseline[-len(rows):],(rows[-1],baseline[-1])
            if not cold:check_surface(out,name)
            print(name,'matched',flush=True)


if __name__=='__main__':
    main(*(Path(p).resolve() for p in sys.argv[1:]))
