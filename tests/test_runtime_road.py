"""Create and replace a road from gameplay, never via the editor road tool."""
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys

from test_road_editor import ROOT, prepare as workshop, samples


def prepare(out):
    project,scene=workshop(out)
    # Only a tiny seed box at the origin. It is far from the car and gets disabled.
    original=(ROOT/'projects/vehicle_v2_workshop/Scenes/workshop.judas').read_text()
    seed=re.search(r'^object 2 .*?^end\n',original,re.M|re.S)[0].replace(
        '45 0.5 140','.1 .1 .1').replace('-15 -0.5 -20','0 0 0')
    scene.write_text(scene.read_text().replace('object 1000 "',seed+'object 1000 "'))
    driver=project.parent/'Assets/Scripts/workshop.js'
    text=driver.read_text().replace('this.t','this.state.t')
    text=text.replace('import {console,world,','import {physics,console,world,')
    text=text.replace('    start(){','''    start(){
        const road=world.entity('2').terrain;
        road.setRoad([{x:-14,y:0,z:21},{x:-14,y:0,z:-10}],7);
        console.log("CREATED "+road.state.revision);
        this.setup();
    }
    setup(){''').replace('restore(){this.start();','''restore(){
        console.log("LOADED "+this.state.t);
        this.setup();''')
    text=text.replace('        const car=world.entity', '''        if(this.state.t===20){
            const road=world.entity('2').terrain;
            const ray=()=>physics.raycast({x:-7,y:3,z:-40},{x:0,y:-1,z:0},5);
            if(ray()?.entity)throw Error("unexpected original support");
            road.setRoad('''+json.dumps([dict(zip(('x','y','z'),map(float,line.split())))
                for line in (out/'create.0.road').read_text().splitlines()])+''',7);
            let rejected=0;
            for(const points of [[{x:1,y:0,z:0},{x:1,y:0,z:0}],
                                 [{x:0,y:0,z:0},{x:0,y:0,z:300}],
                                 [{x:0,y:0,z:0},{x:0,y:8,z:1}]]){
                try{road.setRoad(points,7);}catch(e){rejected++;}
            }
            console.log("REPLACED "+JSON.stringify([road.state.revision,rejected,ray().entity.id]));
        }
        const car=world.entity''',1)
    driver.write_text(text)
    return project


def assets(project):
    root=project.parent/'Assets'
    return {p.relative_to(root):hashlib.sha256(p.read_bytes()).digest()
            for p in root.rglob('*') if p.is_file()}


def verify(log,cold=False):
    if not cold:
        assert 'CREATED 1' in log and 'REPLACED [2,3,"2"]' in log,log[-600:]
        return samples(log)
    assert 'LOADED ' in log and 'REPLACED' not in log
    tick=int(re.search(r'LOADED (\d+)',log)[1])
    assert 90<=tick<=130,tick
    drive=[json.loads(line) for line in re.findall(r'ROAD (\[[^\n]+?\])',log)]
    drive=[p for p in drive if tick<p[0]<=450]
    assert [p[0] for p in drive]==list(range((tick//15+1)*15,451,15))
    assert all(p[4]==4 and .65<p[2]<.95 for p in drive)
    assert drive[-1][3]<-35 and drive[-1][1]>-10
    return drive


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
        for cold in ([False,True] if size=='1280x720' else [False]):
            name=('cold-' if cold else '')+api+size
            route=out/(name+'.txt')
            commands=(f'LOAD_SLOT test-bend-{api} 2\nWAIT_SERVICES save 30000 2\n' if cold else
                      f'SAVE_SLOT test-bend-{api} 55\nWAIT_SERVICES save 30000 55\n' if size=='1280x720' else '')
            route.write_text('FRAMES 231\nENTITY 100\nFRAME_SECONDS 0.033333333\nPRESENT_ALL\n'+commands+
                             'EXPECT_VIEWPORT '+size.replace('x',' ')+' 30\n'+
                             ''.join(f'SCREENSHOT {i} {out}/{name}-{i}.png\n' for i in [5,90,175]))
            log=launch(name,[game/'judas'],JUDAS_ENGINE_ROOT=str(game/'engine'),JUDAS_TEST_SCRIPT=str(route),
                       JUDAS_WINDOW_SIZE=size,JUDAS_GRAPHICS=api)
            rows=verify(log,cold)
            assert rows==baseline[-len(rows):],(rows[-1],baseline[-1])
            print(name,'matched',flush=True)


if __name__=='__main__':
    main(*(Path(p).resolve() for p in sys.argv[1:]))
