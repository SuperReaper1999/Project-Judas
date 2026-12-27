"""Guarded hardware runner: BUILD FRESH_OUTPUT [strip tee cross pond river gridpond gridriver]."""
from desktop_planet_stamp import ROOT, fixture
from pathlib import Path
import subprocess, sys, os, json, re

def check(build, out, mode, api, size):
    out.mkdir(parents=True)
    project,scene=fixture(build,out,True)
    advanced=mode in ('gridpond','gridriver')
    if advanced:
        project.write_text(project.read_text().replace('advanced-fluid-dynamics "false"', 'advanced-fluid-dynamics "true"'))
    probe=project.parent/'Assets/scripts/explorer.js'
    probe.write_text(probe.read_text().replace("const hits=[];", "const hits=[],ids=[];")
        .replace("hits.push(", "ids.push(h?Number(h.entity.id):0);hits.push(")
        .replace("this.done=true;", """console.log("OWNERS "+JSON.stringify(ids));
  const wet=[];
  for(const x of [-1,1,20])for(const z of [-1,1]){
   const sample=world.fluidSample({x,y:-.5,z},{x:0,y:1,z:0},.02,.01,{x:1,y:0,z:0});
   wet.push(sample.immersion);
  }
  console.log("SITE_WATER "+JSON.stringify(wet));
  console.log("SITE_GRID "+world.gridWaterRegions.length);
  this.done=true;"""))
    env=dict(os.environ,SDL_AUDIODRIVER='dummy',JUDAS_GRAPHICS=api)
    for key in ('CONFIG','STATE','CACHE','DATA'):
        env['XDG_'+key+'_HOME']=str(out/key)
    if size=='1920x1080':
        env['JUDAS_EDITOR_AUTOTEST_1080']='1'
    def launch(name,**args):
        log=out/(name+'.log')
        with log.open('w') as f:
            subprocess.run([build/'judas_editor',project],cwd=ROOT,timeout=150,check=True,
                           env=dict(env,JUDAS_EDITOR_AUTOTEST=str(out/name),**args),stdout=f,stderr=subprocess.STDOUT)
        data=log.read_text()
        assert ('renderer=Vulkan' in data)==(api=='vulkan') and 'FAIL' not in data,log
        return data
    edit=launch('edit',JUDAS_EDITOR_AUTOTEST_COMMANDS='site-'+mode)
    assert 'saved connected terrain: PASS' in edit and '[drawable] '+size in edit
    descriptor=json.loads(json.loads(re.search(r'planet.surface (".*")',scene.read_text())[1]))
    assert len(descriptor['patches'])==1
    ids=re.findall('terrain.asset "([^"]+)"',scene.read_text())
    assert len(set(ids))==len(ids)==4
    grids=[json.loads((project.parent/'Authoring'/('planet-'+key+'.judasterrain2')).read_text()) for key in ids]
    a,b,c,d=[g['heights'] for g in grids]
    assert a[-33:]==b[:33] and c[-33:]==d[:33]
    assert a[32::33]==c[::33] and b[32::33]==d[::33]
    for suffix in ['0.play','0.drive','0.resident','0.capture','1.quit']:
        (out/('play.'+suffix)).touch()
    play=launch('play',JUDAS_EDITOR_AUTOTEST_PLAY_SIZE='1',JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1')
    assert 'finished 0' in play and 'diagnostics=0' in play, out
    hits=json.loads(re.search(r'PLANET (\[.*?\])',play)[1])
    print(api,size,mode,hits,flush=True)
    assert len(hits)==9 and min(hits)>-6 and max(hits)<1
    owners=json.loads(re.search(r'OWNERS (\[.*?\])',play)[1])
    wet=json.loads(re.search(r'SITE_WATER (\[.*?\])',play)[1])
    if advanced:
        assert 'restore saved planetary grid: PASS' in edit, out
        assert 'Grid water paused' not in play and 'Grid water rendering failed' not in play
        assert 'SITE_GRID 1' in play
    if advanced or mode in ('pond','river'):
        assert max(hits)<-.5 and wet==[1,1,1,1,0,0], (hits,wet)
        assert set(owners)=={10,11,12,13}, owners
    else:
        assert min(hits)>.06 and set(owners)=={100} and max(wet)==0, (hits,owners,wet)

if __name__=='__main__':
    build,out=(Path(x).resolve() for x in sys.argv[1:3])
    for api in ('opengl','vulkan'):
        for size in ('1280x720','1920x1080'):
            for mode in sys.argv[3:] or ('strip','tee','cross','pond','river','gridpond','gridriver'):
                check(build,out/(api+size+mode),mode,api,size)
