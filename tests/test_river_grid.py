"""Closed Advanced river across one seam. Run with workspace_storage.py run."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

from test_river_pair import ROOT, fixture, beds


BLOCK=os.environ.get("JUDAS_GRID_BLOCK")=="1"
BEND=os.environ.get("JUDAS_GRID_BEND")=="1"


FORK=os.environ.get("JUDAS_GRID_FORK","")
assert FORK in ("","y","net") and not (FORK and BEND)
ARMS=[(-10,12.5),(-4.5,15.5),(7,3.5)] if FORK=="net" else [(-6,6),(6,6)]


def point(x,z):
    return f"{{x:{x},y:-.5,z:{z}}}"


def prepare(out,build):
    if BLOCK:
        from desktop_terrain_block import prepare_block
        project,scene,_=prepare_block(build,out,'river')
        scene.write_text(scene.read_text().replace('position 2 2 10','position 2 -0.9 10'))
    else:
        project,scene=fixture(out,0)
    project.write_text(project.read_text().replace('advanced-fluid-dynamics "false"',
                                                  'advanced-fluid-dynamics "true"'))
    scene.write_text(scene.read_text().replace('basic water, advanced OFF','River mode switch').replace('position 2 -0.9 10','position 0 -0.9 4'))
    player=project.parent/'Assets/scripts/player.js'
    text=player.read_text().replace('this.tick','this.state.tick')
    text=text.replace('STILLWATER / BASIC WATER','STILLWATER / BEND SWIM' if BEND else 'STILLWATER / SEAM SWIM')
    text=text.replace('this.state.tick>465','this.state.tick>465 && this.state.tick<540')
    text=text.replace('Basic Water / 3.2 m/s river','Water Brush / seam swim')
    text=text.replace('Drift across the tile boundary.', 'Automatic swim across the tile boundary.')
    text=text.replace("Drift under the protected span.","Swim across the joined bed.")
    text=text.replace("mul(look,input.axis('move_y'))","mul(look,this.state.tick>=100 && this.state.tick<355?1:0)")
    start=text.index('  if(this.state.tick%15')
    end=text.index('  if(water.immersion>0)',start)
    probe='''  const n=this.state.tick;
  const grids=world.gridWaterRegions;
  if(n===45 && grids.length){
   console.log("PULSE "+grids[0].gridWater.impulse({x:.5,y:-.5,z:1.5},{x:0,y:0,z:-3000},.8));
  }
  if(n%15===0 || (n>=44 && n<=65)){
   const s=grids.length?grids[0].gridWater.state:null;
   const samples=[];
   for(const z of [-1.5,-.5,0,.5,1.5]){
    const hit=physics.raycast({x:.5,y:2,z},{x:0,y:-1,z:0},20,{ignored:[this.entity]});
    const w=world.fluidSample({x:.5,y:-.5,z},up,.1,.1,right);
    const top=world.fluidSample({x:.5,y:0,z},up,.4,.1,right);
    samples.push([Number(hit.entity.id),hit.point.y,w.immersion,w.velocity.z,top.immersion]);
   }
   console.log("GRID "+JSON.stringify([n,grids.length,pose.position.z,this.immersion,water.velocity.z,
    s?s.quantity:0,s?s.initialQuantity:0,s?s.addedQuantity:0,s?s.removedQuantity:0,s?s.paused:false,samples]));
  }
'''
    if FORK:
        scene.write_text(scene.read_text().replace('position 0 -0.9 4','position 0 -0.9 2.5'))
        probe=probe.replace('{x:.5,y:-.5,z:1.5}',point(*ARMS[0])).replace('},.8)', '},1.3)')
        probe=probe.replace('if(n%15','if(n===1 || n%15')
    if BEND:
        scene.write_text(scene.read_text().replace('position 0 -0.9 4','position 2 -0.9 4'))
        probe=probe.replace('x:.5,y:-.5,z:1.5','x:-2.5,y:-.5,z:9.5').replace('x:0,y:0,z:-3000','x:1800,y:0,z:-3000')
        probe=probe.replace('x:.5,','x:2.5,').replace('if(n%15','if(n===1 || n%15')
    if BEND or FORK:
        points=[(-2.5,9.5),(-2.5,-9.5),(-6,0),(-2.5,0)]
        if FORK:
            gap=[(-10,19),(5,12)] if FORK=="net" else [(0,10)]
            points=ARMS+[(.5,-4.5)]+gap+[(-8,-4),(8,-4)]
        probes="""   for(const p of [%s]){
    const probe=world.fluidSample(p,up,.1,.1,right);
    const surface=world.fluidSample({x:p.x,y:0,z:p.z},up,.4,.1,right);
    samples.push([probe.immersion,probe.velocity.x,probe.velocity.z,surface.immersion]);
   }
""" % ",".join(point(*p) for p in points)
        probe=probe.replace('   console.log("GRID ',probes+'   console.log("GRID ')
    player.write_text(text[:start]+probe+text[end:])
    return project,scene


def verify(log,advanced=True,reload=False,quiet=False,on_land=False):
    rows={r[0]:r for r in map(json.loads,re.findall(r'GRID (\[[^\n]+?\]\]\])',log))}
    print('observed',min(rows),max(rows),rows[max(rows)][:10],flush=True)
    assert 'Grid water paused' not in log
    for n,count,z,wet,vz,q,initial,added,removed,paused,samples in rows.values():
        assert count==int(advanced) and not paused and added==removed==0 and abs(q-initial)<.0001
        for i,(tile,y,w,v,top) in enumerate(samples[:5]):
            south,north=(53,52) if BLOCK else (50,51)
            assert tile in (south,north) and (i==2 or tile==(north if i<2 else south)) and abs(y+3)<.01,(tile,y,i)
        if FORK:
            assert all(p==[0,0,0,0] for p in samples[6+len(ARMS):])
            if advanced:
                assert q>0
            else:
                assert all(p[2]<0 for p in samples[5:6+len(ARMS)])
            continue
        if BEND:
            upstream,downstream,chord,shortcut=samples[5:]
            assert chord==shortcut==[0,0,0,0]
            if advanced:
                assert abs(q-590.43359375)<.0001
            else:
                assert upstream[1]>1 and downstream[1]<-1
            continue
        if advanced:
            assert abs(q-660.375)<.0001  # terrain solids exclude part of the 1008 m³ footprint
        else:
            assert all(abs(p[3]+3.2)<.001 for p in samples)
    if not advanced:
        return rows
    if not reload:
        assert log.count('PULSE true')==int(not quiet) and rows[15][2]>(2 if FORK else 3)
        assert all(s[2]>.5 for s in rows[44][-1][:5])
        if FORK:
            assert all(p[0]>.5 for p in rows[1][-1][5:6+len(ARMS)])
        elif BEND:
            assert all(p[0]>.5 for p in rows[1][-1][5:7])
        elif not quiet:
            assert rows[46][-1][1][3]<rows[44][-1][1][3]-.03
            assert abs(rows[90][-1][1][4]-rows[44][-1][1][4])>.0001
    else:
        assert 'PULSE true' not in log
    if on_land:
        assert all(row[3]==0 for row in rows.values())
        return rows
    assert rows[360][2]<-3 and all(rows[n][3]>0 for n in range(150,361,15))
    return rows


def main(build,out):
    out.mkdir()
    project,scene=prepare(out,build)
    env=dict(os.environ,SDL_AUDIODRIVER='dummy',XDG_DATA_HOME=str(out/'data'),
             XDG_CONFIG_HOME=str(out/'config'),XDG_CACHE_HOME=str(out/'cache'),XDG_STATE_HOME=str(out/'state'))
    def launch(name,args,**extra):
        log,err=out/(name+'.log'),out/(name+'.stderr')
        with log.open('w') as stdout,err.open('w') as stderr:
            subprocess.run(args,cwd=ROOT,env=dict(env,**extra),timeout=180,check=True,
                           stdout=stdout,stderr=stderr)
        return log.read_text()+'\n'+err.read_text()

    def editor(action,api='opengl',size='1280x720',variant=''):
        name=variant+action+api+size
        request=('block-' if BLOCK else '')+('bend-' if BEND else FORK+'-' if FORK else '')+action
        if variant!='back-':
            (out/(name+'.0.river-grid')).write_text(request)
        if action=='check':
            for suffix in ['0.play','0.drive','0.resident','0.capture','1.quit']:
                (out/(name+'.'+suffix)).touch()
        extra={'JUDAS_EDITOR_AUTOTEST_1080':'1'} if size=='1920x1080' else {}
        log=launch(name,[build/'judas_editor',project],JUDAS_EDITOR_AUTOTEST=str(out/name),
                   JUDAS_EDITOR_AUTOTEST_PLAY_SIZE='1',JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1',
                   JUDAS_GRAPHICS=api,**extra)
        if variant!='back-':
            assert f'[river-grid] {request} PASS' in log,log[-500:]
        if action=='check':
            assert 'finished 0' in log and 'diagnostics=0' in log
            return verify(log,advanced=variant!="back-",quiet=variant=="quiet-",on_land=(variant.startswith("arm-") or (variant in ("quiet-","pulse-") and (BEND or FORK))))
        if not BLOCK:
            return beds(project,scene)
        keys=re.findall(r'terrain.asset "([^"]+)"',scene.read_text())
        assert len(set(keys))==len(keys)==4
        directory=project.parent/'Authoring'
        fields=[json.loads((directory/f'lake-{k}.judasterrain2').read_text())['heights'] for k in keys]
        a,b,c,d=fields
        assert a[-65:]==b[:65] and c[-65:]==d[:65]
        assert a[64::65]==c[::65] and b[64::65]==d[::65]
        return fields

    original=editor('new')
    assert editor('grid','vulkan')==original
    if BEND or FORK:
        edited=editor('edit','opengl')
        assert all(a!=b for a,b in zip(original,edited))
        original=edited
    shutil.copyfile(scene,out/'grid.judas')
    assert editor('back')==original
    shutil.copyfile(scene,out/'back.judas')
    editor('check',variant='back-')
    shutil.copyfile(out/'grid.judas',scene)
    player=project.parent/'Assets/scripts/player.js'
    text=player.read_text()
    if FORK:
        saved=scene.read_text()
        scene.write_text(saved.replace('position 0 -0.9 2.5','position 20 2 4'))
    if BEND:
        saved=scene.read_text()
        scene.write_text(saved.replace('position 2 -0.9 4','position 20 2 4'))
        pulse=editor('check',variant='pulse-')
    player.write_text(text.replace('n===45 &&','n===0 &&'))
    quiet=editor('check',variant='quiet-')
    if FORK:
        for i,arm in enumerate(ARMS):
            player.write_text(text.replace('impulse('+point(*ARMS[0]),'impulse('+point(*arm)))
            pulse=editor('check',variant=f'arm-{i}-')
            assert pulse[44]==quiet[44]
            outlet=5+len(ARMS)
            def change(n,k):
                return abs(pulse[n][-1][k][2]-quiet[n][-1][k][2])
            response=max(change(n,outlet) for n in range(90,451,15))
            print('Arm',i,change(46,5+i),change(46,outlet),response,flush=True)
            assert change(46,5+i)>.01 and change(46,outlet)<.0001 and response>.0001
        scene.write_text(saved)
    player.write_text(text)
    if BEND:
        scene.write_text(saved)
        assert pulse[44]==quiet[44]
        def delta(n,point,field):
            return pulse[n][-1][point][field]-quiet[n][-1][point][field]
        for n in (46,90,210,330,450):
            print('Pulse',n,delta(n,5,2),delta(n,2,3),delta(n,6,2),delta(n,6,3),flush=True)
        assert delta(46,5,2)<-.03 and abs(delta(46,6,2))<.0001
        assert abs(delta(90,2,3))>.0001
        assert abs(delta(450,6,2))>.0001 and abs(delta(450,6,3))>.0001
    cases=[(api,size) for api in ('opengl','vulkan') for size in ('1280x720','1920x1080')]
    for api,size in cases:
        print('Play',api,size,flush=True)
        active=editor('check',api,size)
        if BEND or FORK:
            continue
        assert active[44]==quiet[44]
        assert abs(active[360][2]-quiet[360][2])>.1
        assert active[46][-1][1][3]<quiet[46][-1][1][3]-.03
        print('pulse vs quiet',active[90][-1][1],quiet[90][-1][1],flush=True)
        assert abs(active[90][-1][1][4]-quiet[90][-1][1][4])>.0001
    launch('export',[build/'judas_export','--native',project,out/'package'])
    game=out/'relocated'
    (out/'package').rename(game)
    project.parent.rename(out/'source-away')
    def play(api,size,reload=False):
        name=('reload-' if reload else '')+api+size
        print(name,flush=True)
        route=out/(name+'.txt')
        commands=''
        if reload:
            commands='LOAD_SLOT test-river 2\nWAIT_SERVICES save 30000 2\n'
        elif size=='1280x720':
            commands='SAVE_SLOT test-river 55\nWAIT_SERVICES save 30000 55\n'
        commands=commands.replace('test-river','test-river-'+api)
        route.write_text('FRAMES 282\nENTITY 64\nFRAME_SECONDS 0.033333333\nPRESENT_ALL\n'+commands+
                         'EXPECT_VIEWPORT '+size.replace('x',' ')+' 30\n'+
                         ''.join(f'SCREENSHOT {i} {out}/{name}-{i}.png\n' for i in [60,120,240,280]))
        log=launch(name,[game/'judas'],JUDAS_ENGINE_ROOT=str(game/'engine'),JUDAS_TEST_SCRIPT=str(route),
                   JUDAS_WINDOW_SIZE=size,JUDAS_GRAPHICS=api)
        return verify(log,reload=reload)
    for api,size in cases:
        rows=play(api,size)
        assert all(rows[n]==active[n] for n in range(15,451,15))
        if size=='1280x720':
            resumed=play(api,size,True)
            assert all(rows[n]==resumed[n] for n in range(135,451,15))
            print('Cold restore matched',flush=True)


if __name__=='__main__':
    main(*(Path(p).resolve() for p in sys.argv[1:]))
