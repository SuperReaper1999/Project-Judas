"""Run under workspace_storage.py run with a desktop build and new evidence directory."""
from pathlib import Path
import json
import os
import re
import shutil
import subprocess
import sys

ROOT=Path(__file__).resolve().parents[1]


NETWORK=os.environ.get("JUDAS_TANK_NETWORK","")
assert NETWORK in ("","chain","branch")
BRANCH=NETWORK=="branch"


def prepare(out):
    game=out/'game'
    shutil.copytree(ROOT/'projects/water_v2_workshop',game)
    scene=game/'Scenes/pool.judas'
    source=scene.read_text()
    source=re.sub(r'^object (\d+) .*?^end\n',lambda m:m[0] if int(m[1])<=11 or int(m[1])==64 else '',
                  source,flags=re.M|re.S)
    pool=re.search(r'^object 2 .*?^end\n',source,re.M|re.S)[0]
    def tank(i,x,z,level,faces=0):
        link=f'faces {faces}' if faces else 'finite-link true'
        count='10 10 10' if faces else '15 10 20'
        return (pool.replace('object 2 ',f'object {i} ').replace('position 0 0 0',f'position {x} 0 {z}')
                .replace('30 10 20',count).replace('fill-height 2',f'fill-height {level}\n fluid-volume.{link}'))
    if NETWORK:
        tanks=tank(2,-4,-2,2 if BRANCH else 2.8,1)+tank(25,0,-2,2.4,7 if BRANCH else 3)+tank(26,4,-2,2,2)
        if BRANCH:
            tanks+=tank(27,0,2,2,8)
        start='0 1.6 -2' if BRANCH else '-4 1.6 -2'
    else:
        tanks=tank(2,-3,0,2.4)+tank(25,3,0,2)
        start='-2 1.6 0'
    scene.write_text(source.replace(pool,tanks).replace('position 0 3.35 6','position '+start))
    player=game/'Assets/scripts/player.js'
    s=player.read_text().replace('import {input,','import {console,input,')
    if BRANCH:
        wave='for(const x of [-1,1])console.log("WAVE "+world.gridWaterRegions[3].gridWater.impulse({x:x,y:1.8,z:1},{x:0,y:0,z:-52000},1.4));'
        s=s.replace("input.axis('move_y')","(tick>=90 && tick<200?-1:0)")
    else:
        s=s.replace("input.axis('move_x')","(tick>=90 && tick<275?1:0)")
        wave=('for(const z of [-3,-1])console.log("WAVE "+world.gridWaterRegions[2].gridWater.impulse({x:3,y:1.8,z:z},{x:-52000,y:0,z:0},1.4));'
              if NETWORK else 'for(const z of [-3,-1,1,3])console.log("WAVE "+world.gridWaterRegions[1].gridWater.impulse({x:1,y:1.8,z:z},{x:-52000,y:0,z:0},1.4));')
    probe='''fixedUpdate(dt){
  const tick=this.state.tick=(this.state.tick??0)+1;
  if(tick===300)WAVE_COMMAND
  if(tick===1 || tick%5===0){
   const values=[tick,this.entity.transform.position.AXIS,this.immersion];
   for(const owner of world.gridWaterRegions){
    const w=owner.gridWater.state;
    values.push(w.quantity,w.initialQuantity,w.addedQuantity,w.removedQuantity,w.paused);
   }
   console.log('PAIR '+JSON.stringify(values));
  }
  '''.replace('WAVE_COMMAND',wave).replace('AXIS','z' if BRANCH else 'x')
    player.write_text(s.replace('fixedUpdate(dt){',probe))
    return game/'water_v2_workshop.judasproj'


def verify(log,cold=False):
    rows={v[0]:v for v in map(json.loads,re.findall(r'PAIR (\[[^\n]+?\])',log))}
    assert rows and 'Grid water paused' not in log
    count=4 if BRANCH else 3 if NETWORK else 2
    for row in rows.values():
        assert len(row)==3+5*count
        assert abs(sum(row[3::5])-sum(row[4::5]))<1e-6
        assert not any(row[5::5]+row[6::5]+row[7::5])
    pre,post=rows[300][3::5],rows[360][3::5]
    print(NETWORK or 'pair','initial',rows[300][4::5],'before wave',pre,'after',post,'position',rows[200][1:3],flush=True)
    assert log.count('WAVE true')==(2 if NETWORK else 4)
    assert post[-1]<pre[-1]-(.01 if NETWORK else 1)
    if not cold:
        initial=rows[1][3::5]
        assert rows[1][1]<0
        if BRANCH:
            assert all(rows[10][3+5*i]>initial[i] for i in (0,2,3))
        else:
            assert initial[0]>initial[-1] and pre[0]<initial[0]-1 and pre[-1]>initial[-1]
    end=200 if NETWORK else 270
    assert rows[end][1]>(2 if NETWORK=='chain' else 0)
    assert all(rows[t][2]>0 for t in range(100,end+1,5))
    return rows


def main(build,out,prepare=prepare,verify=verify,*,cold_1080=False):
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
        save = size=='1280x720' or cold_1080
        slot = 'test-tanks-'+api+('-1080' if size=='1920x1080' else '')
        for cold in ([False,True] if save else [False]):
            name=('cold-' if cold else '')+api+size
            route=out/(name+'.txt')
            commands=(f'LOAD_SLOT {slot} 2\nWAIT_SERVICES save 30000 2\n' if cold else
                      f'SAVE_SLOT {slot} 26\nWAIT_SERVICES save 30000 26\n' if save else '')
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
