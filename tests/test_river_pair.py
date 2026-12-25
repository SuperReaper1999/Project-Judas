"""Two terrain revisions, one Basic river. Run through workspace_storage.py run."""
import json
import os
from pathlib import Path
import re
import subprocess
import sys

from test_lake_editor import ROOT, prepare


def fixture(out,side):
    project,scene=prepare(out,river=True)
    text=scene.read_text()
    tile=re.search(r'^object 50 .*?^end\n',text,re.M|re.S)[0]
    scene.write_text(text.replace(tile,tile.replace('position 0 0.3 0','position 0 0.3 32')+
        tile.replace('object 50 ','object 51 ').replace('position 0 0.3 0','position 0 0.3 -32')))
    if side>=2:
        x,z={2:(-16,18),3:(-5,23),4:(10,5)}[side]
        scene.write_text(scene.read_text().replace("position 2 -0.9 10",f"position {x} -0.9 {z}"))
    elif side:
        scene.write_text(scene.read_text().replace("position 2 -0.9 10",f"position {side*10} -0.9 10"))
    player=project.parent/'Assets/scripts/player.js'
    text=player.read_text().replace('Drift under the protected span.', 'Drift across the tile boundary.')
    if side>=2:
        text=text.replace("3.2 m/s river","5 m/s linked river").replace("x:2,y:48,z:0","x:0,y:74,z:0")
    start=text.index('   const deck=')
    end=text.index('\n  }',start)
    player.write_text(text[:start]+'''   const samples=[];
   for (const z of [-1,-.05,0,.05,1]) {
    const hit=physics.raycast({x:2,y:1,z},{x:0,y:-1,z:0},20,{ignored:[this.entity]});
    const w=world.fluidSample({x:2,y:-1,z},up,.01,.02,right);
    samples.push([z,Number(hit.entity.id),hit.point.y,w.immersion,w.velocity.x,w.velocity.z]);
   }
   console.log("SEAM "+JSON.stringify(samples));'''+text[end:])
    return project,scene


def beds(project,scene):
    assets=re.findall(r'terrain.asset "([a-f0-9]+)"',scene.read_text())
    assert len(set(assets))==len(assets)==2
    folder=project.parent/'Authoring'
    a,b=[json.loads((folder/f'lake-{k}.judasterrain2').read_text())['heights'] for k in assets]
    assert a[:65]==b[-65:]
    assert all((folder/'Lakes'/f'{k}.lake').is_file() for k in assets)
    return a,b


def drift(log,side):
    cross=json.loads(re.search(r'SEAM (\[\[.*?\]\])',log)[1])
    assert len(cross)==5 and {p[1] for p in cross}=={50,51},cross
    for z,tile,y,wet,vx,vz in cross:
        assert (z==0 or tile==(50 if z>0 else 51)) and abs(y+3)<.01,cross
        assert wet==1 and abs(vx-cross[0][4])<.001 and abs(vz-cross[0][5])<.001 and vz<-3,cross
    rows=[json.loads(x) for x in re.findall(r'DRIFT (\[.*?\])',log)]
    rows=[r for r in rows if r[0]<=450]
    assert [r[0] for r in rows]==list(range(15,451,15))
    if side>=2:
        assert rows[-1][3]<-7 and abs(rows[-1][1])<4.5,rows[-1]
        assert all(r[4]>0 and r[6]<0 and r[5]**2+r[6]**2<=25.001 for r in rows)
        assert all(a[3]>b[3] for a,b in zip(rows,rows[1:]))
        assert abs(rows[-1][5])<.001 and abs(rows[-1][6]+5)<.001
        if side==4:
            assert rows[0][1]>9 and rows[0][5]<-4
        else:
            assert rows[0][3]>17 and (rows[0][5]>4 if side==2 else rows[0][5]<-1)
            assert any(6<r[3]<10 and r[5]>2 and r[6]<-4 for r in rows)
        return rows
    assert rows[0][3]>9 and rows[-1][3]<-4,rows[-1]
    if side:
        assert rows[0][1]*side>9 and rows[0][5]*side<-2
        assert all(r[4]>0 and r[6]<-2 and abs(r[5])<2.3 for r in rows)
        assert abs(rows[-1][1])<5 and rows[-1][6]<-3.19 and abs(rows[-1][5])<.001
        assert all(a[3]>b[3] for a,b in zip(rows,rows[1:]))
        return rows
    assert all(r[4]>0 and r[6]<-3 for r in rows if abs(r[3])<4)
    assert all(a[3]>b[3] for a,b in zip(rows,rows[1:]) if abs(a[3])<4)
    return rows


def main(build,out):
    out.mkdir()
    side=int(os.environ.get('JUDAS_RIVER_INLET','0'))
    assert side in (-1,0,1,2,3,4)
    project,scene=fixture(out,side)
    env=dict(os.environ,SDL_AUDIODRIVER='dummy',XDG_DATA_HOME=str(out/'data'),
             XDG_CONFIG_HOME=str(out/'config'),XDG_CACHE_HOME=str(out/'cache'),XDG_STATE_HOME=str(out/'state'))

    def launch(name,args,**extra):
        log=out/(name+'.log')
        err=out/(name+'.stderr')
        with log.open('w') as handle,err.open('w') as diagnostics:
            subprocess.run(args,cwd=ROOT,env=dict(env,**extra),timeout=180,check=True,
                           stdout=handle,stderr=diagnostics)
        return log.read_text()+'\n'+err.read_text()

    def editor(name,action,api,size):
        request=('net-' if side>=2 else 'join-' if side else '')+action
        (out/(name+'.0.river-pair')).write_text(request)
        if action=='check':
            for suffix in ['0.play','0.drive','0.resident','0.capture','1.quit']:
                (out/(name+'.'+suffix)).touch()
        extra={'JUDAS_EDITOR_AUTOTEST_1080':'1'} if size=='1920x1080' else {}
        log=launch(name,[build/'judas_editor',project],JUDAS_EDITOR_AUTOTEST=str(out/name),
                   JUDAS_EDITOR_AUTOTEST_PLAY_SIZE='1',JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1',JUDAS_GRAPHICS=api,**extra)
        assert f'[river-pair] {request} PASS' in log,log[-500:]
        if action=='check':
            assert 'finished 0' in log and 'diagnostics=0' in log
            return drift(log,side)
        return beds(project,scene)

    a,b=editor('new','new','opengl','1280x720')
    c,d=editor('edit','edit','vulkan','1920x1080')
    assert abs(a[34]+4.3)<.001 and abs(c[34]+3.3)<.001
    base,=(project.parent/'Authoring/Lakes').glob('*.base')
    original=json.loads(base.read_text())['heights']
    for old,new in [(a,c),(b,d)]:
        assert sum(x!=z and y==z for x,y,z in zip(old,new,original))>10
    print('Pair creation, reopen, edit, Undo/Redo and shared edge passed',flush=True)
    cases=[(api,size) for api in ('opengl','vulkan') for size in ('1280x720','1920x1080')]
    expected=None
    for api,size in cases:
        rows=editor('play-'+api+size,'check',api,size)
        if expected is None:
            expected=rows
        assert rows==expected
        print('Play',api,size,rows[-1],flush=True)
    launch('export',[build/'judas_export','--native',project,out/'package'])
    game=out/'relocated'
    (out/'package').rename(game)
    project.parent.rename(out/'source-away')
    for api,size in cases:
        name=api+size
        route=out/(name+'.txt')
        route.write_text('FRAMES 242\nENTITY 64\nFRAME_SECONDS 0.033333333\nPRESENT_ALL\n'+
                         'EXPECT_VIEWPORT '+size.replace('x',' ')+' 30\n'+
                         ''.join(f'SCREENSHOT {i} {out}/{name}-{i}.png\n' for i in [88,120,156,240]))
        log=launch(name,[game/'judas'],JUDAS_ENGINE_ROOT=str(game/'engine'),JUDAS_TEST_SCRIPT=str(route),
                   JUDAS_WINDOW_SIZE=size,JUDAS_GRAPHICS=api)
        rows=drift(log,side)
        assert rows==expected
        print('Export',api,size,rows[-1],flush=True)


if __name__=='__main__':
    main(*(Path(p).resolve() for p in sys.argv[1:]))
