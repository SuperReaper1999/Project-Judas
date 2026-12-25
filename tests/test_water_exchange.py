"""Run under workspace_storage.py run with a desktop build and new evidence directory."""
from pathlib import Path
import json
import os
import re
import shutil
import subprocess
import sys

ROOT=Path(__file__).resolve().parents[1]


def prepare(out):
    game=out/'game'
    shutil.copytree(ROOT/'projects/water_v2_workshop',game)
    scene=game/'Scenes/pool.judas'
    source=scene.read_text()
    source=re.sub(r'^object (\d+) .*?^end\n',lambda m:m[0] if int(m[1])<=11 or int(m[1])==64 else '',
                  source,flags=re.M|re.S)
    pool=re.search(r'^object 2 .*?^end\n',source,re.M|re.S)[0]
    def tank(i,x,level):
        return (pool.replace('object 2 ',f'object {i} ').replace('position 0 0 0',f'position {x} 0 0')
                .replace('30 10 20','15 10 20').replace('fill-height 2',f'fill-height {level}\n fluid-volume.finite-link true'))
    scene.write_text(source.replace(pool,tank(2,-3,2.4)+tank(25,3,2.0))
                     .replace('position 0 3.35 6','position -2 1.6 0'))
    player=game/'Assets/scripts/player.js'
    s=player.read_text().replace('import {input,','import {console,input,')
    s=s.replace('fixedUpdate(dt){','''fixedUpdate(dt){
  const tick=this.state.tick=(this.state.tick??0)+1;
  if(tick===300)for(const z of [-3,-1,1,3])console.log("WAVE "+world.gridWaterRegions[1].gridWater.impulse({x:1,y:1.8,z:z},{x:-52000,y:0,z:0},1.4));
  if(tick===1 || tick%5===0){
   const pair=world.gridWaterRegions;
   const a=pair[0].gridWater.state,b=pair[1].gridWater.state;
   console.log('PAIR '+JSON.stringify([tick,pair.length,a.quantity,b.quantity,a.initialQuantity,b.initialQuantity,
    a.addedQuantity,a.removedQuantity,b.addedQuantity,b.removedQuantity,a.paused,b.paused,
    this.entity.transform.position.x,this.immersion]));
  }
  ''').replace("input.axis('move_x')","(tick>=90 && tick<275?1:0)")
    player.write_text(s)
    return game/'water_v2_workshop.judasproj'


def verify(log,cold=False):
    rows={v[0]:v for v in map(json.loads,re.findall(r'PAIR (\[[^\n]+?\])',log))}
    assert rows and 'Grid water paused' not in log
    for t,n,a,b,x,y,*rest in rows.values():
        assert n==2 and x>y and abs(a+b-x-y)<1e-6 and not any(rest[:6])
    start=120 if cold else 5
    seq=[rows[i][2] for i in range(start,361,5)]
    print('left',seq[0],min(seq),max(seq),'total',sum(rows[360][2:4]),'swim',rows[270][-2:],flush=True)
    if not cold:
        assert rows[1][2]>min(seq)+1 and rows[1][-2]<0
        assert log.count("WAVE true")==4 and rows[360][2]>rows[300][2]+1
    assert rows[270][-2]>0 and all(rows[i][-1]>0 for i in range(100,271,5))
    return rows


def main(build,out):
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
        assert all(rows[t]==baseline[t] for t in range(5,361,5))
    launch('export',[build/'judas_export','--native',project,out/'package'])
    game=out/'relocated'
    (out/'package').rename(game)
    project.parent.rename(out/'source-away')
    for api,size in cases:
        for cold in ([False,True] if size=='1280x720' else [False]):
            name=('cold-' if cold else '')+api+size
            route=out/(name+'.txt')
            commands=(f'LOAD_SLOT test-tanks-{api} 2\nWAIT_SERVICES save 30000 2\n' if cold else
                      f'SAVE_SLOT test-tanks-{api} 26\nWAIT_SERVICES save 30000 26\n' if size=='1280x720' else '')
            route.write_text('FRAMES 200\nENTITY 64\nFRAME_SECONDS 0.033333333\nPRESENT_ALL\n'+commands+
                             'EXPECT_VIEWPORT '+size.replace('x',' ')+' 30\n'+
                             ''.join(f'SCREENSHOT {i} {out}/{name}-{i}.png\n' for i in [5,90,175]))
            log=launch(name,[game/'judas'],JUDAS_ENGINE_ROOT=str(game/'engine'),JUDAS_TEST_SCRIPT=str(route),
                       JUDAS_WINDOW_SIZE=size,JUDAS_GRAPHICS=api)
            rows=verify(log,cold)
            assert all(rows[t]==baseline[t] for t in range(120 if cold else 5,361,5))
            if cold:assert min(t for t in rows if t>10)>45
            print(name,'matched',flush=True)


if __name__=='__main__':
    main(*(Path(p).resolve() for p in sys.argv[1:]))
