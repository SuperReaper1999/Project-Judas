"""Gameplay terrain brush, two real owners. Run via workspace_storage.py run."""
import json
import os
from pathlib import Path
import re
import subprocess
import sys

from test_river_pair import ROOT, fixture


def prepare(out):
    project,scene=fixture(out,0)
    scene.write_text(scene.read_text().replace('position 2 -0.9 10','position 0 1.3 5'))
    player=project.parent/'Assets/scripts/player.js'
    text=player.read_text().replace('this.tick','this.state.tick').replace(
        'restore(){this.start();}',"restore(){this.start();console.log('RESTORED '+this.state.done);}")
    text=text.replace('STILLWATER / BASIC WATER','TERRAIN / PAIRED DABS').replace(
        'Drift across the tile boundary.', 'Watch the ground change and cross the join.')
    text=text.replace('if(length(direction)>1)', '''if(this.state.tick>155 && this.state.tick<315)direction=forward;
  if(length(direction)>1)''')
    player.write_text(text[:text.index('  // The same public query')]+'''
  const t=this.state.tick;
  const ray=z=>physics.raycast({x:0,y:8,z},{x:0,y:-1,z:0},20,{ignored:[this.entity]});
  const a=ray(.5),b=ray(-.5),mid=ray(0);
  const first=a.entity.terrain,second=b.entity.terrain;
  const h=[a.point.y,mid.point.y,b.point.y];
  if(Number(a.entity.id)!==50 || Number(b.entity.id)!==51 || Math.abs(h[0]-h[2])>.001 ||
     first.state.busy!==second.state.busy)throw Error("partial publication");
  if(t>=10 && !first.state.busy){
   if(this.state.pending){
    this.state.pending=false;
    console.log('DAB '+JSON.stringify([this.state.done,...h]));
   }
   const i=this.state.done??0;
   if(i<5){
    const options={kind:['raise','lower','flatten','smooth','paint'][i],strength:i===1 ? .25 : 1,
                   radius:4,height:.2,layer:2,neighbour:b.entity.id};
    if(!first.surfaceBrush(mid.point,options)||first.surfaceBrush(mid.point,options))throw Error("busy");
    this.state.done=i+1;this.state.pending=true;
   }else if(t%15===0)console.log('WALK '+JSON.stringify([t,pose.position.z,pose.position.y,state.supported,...h]));
  }
'''+text[text.index('  motor.velocity=velocity;'):].replace(
        'Swimming immersion: ${Math.round(this.immersion*100)}%\\nBasic Water / 3.2 m/s river',
        'Dabs: ${this.state.done??0}/5'))
    return project


def verify(log,cold=False):
    def records(label):
        return [json.loads(row) for row in re.findall(label+r' (\[[^\n]*?\])',log)]
    dabs=records('DAB')
    walk=records('WALK')
    assert any(t<=150 and z>4 and grounded for t,z,y,grounded,*h in walk),walk[:3]
    assert any(t>=315 and z<-3 and grounded for t,z,y,grounded,*h in walk),walk[-3:]
    if cold:
        assert 'RESTORED 5' in log and not dabs
    else:
        assert [r[0] for r in dabs]==[1,2,3,4,5],dabs
        assert abs(dabs[0][2]-dabs[1][2]-.25)<.001 and abs(dabs[2][2]-.5)<.001,dabs
        assert dabs[2][2]!=dabs[3][2] and dabs[3][1:]==dabs[4][1:],dabs
    return walk[-1][4:]


def main(build,out,prepare=prepare,verify=verify,save_frame=55,cold_all=False):
    out.mkdir()
    project=prepare(out)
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
        assert rows==baseline,(rows,baseline)
    launch('export',[build/'judas_export','--native',project,out/'package'])
    game=out/'relocated'
    (out/'package').rename(game)
    project.parent.rename(out/'source-away')
    for api,size in cases:
        checkpoint=cold_all or size=='1280x720'
        slot=f'test-tiles-{api}-{size}' if cold_all else f'test-tiles-{api}'
        for cold in ([False,True] if checkpoint else [False]):
            name=('cold-' if cold else '')+api+size
            route=out/(name+'.txt')
            commands=(f'LOAD_SLOT {slot} 2\nWAIT_SERVICES save 30000 2\n' if cold else
                      f'SAVE_SLOT {slot} {save_frame}\nWAIT_SERVICES save 30000 {save_frame}\n' if checkpoint else '')
            route.write_text('FRAMES 200\nENTITY 64\nFRAME_SECONDS 0.033333333\nPRESENT_ALL\n'+commands+
                             'EXPECT_VIEWPORT '+size.replace('x',' ')+' 30\n'+
                             ''.join(f'SCREENSHOT {i} {out}/{name}-{i}.png\n' for i in [5,90,175]))
            log=launch(name,[game/'judas'],JUDAS_ENGINE_ROOT=str(game/'engine'),JUDAS_TEST_SCRIPT=str(route),
                       JUDAS_WINDOW_SIZE=size,JUDAS_GRAPHICS=api)
            rows=verify(log,cold)
            assert rows==baseline,(rows,baseline)
            print(name,'matched',flush=True)


if __name__=='__main__':
    main(*(Path(p).resolve() for p in sys.argv[1:]))
