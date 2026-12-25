"""Opt-in earthworks with the powered Vehicles Workshop car and two real landscapes."""
import json
import os
from pathlib import Path
import re
import subprocess
import sys

from test_runtime_road import ROOT, assets, prepare as road_fixture, samples


def prepare(out):
    project=road_fixture(out)
    scene=project.parent/'Scenes/workshop.judas'
    original=(ROOT/'projects/vehicle_v2_workshop/Scenes/workshop.judas').read_text()
    tile=re.search(r'^object 50 .*?^end\n',original,re.M|re.S)[0]
    pair=tile.replace('62 0 -25','-10 -0.55 14')+tile.replace('62 0 -25','-10 -0.55 -50').replace('object 50 ','object 51 ')
    scene.write_text(scene.read_text().replace('object 2 "',pair+'object 2 "'))
    player=project.parent/'Assets/Scripts/workshop.js'
    text=player.read_text()
    route=json.loads(re.search(r'road.setRoad\((\[\{"x".*?\]),7\);',text)[1])[:-1]
    text=text[:text.index('    start(){')]+'''    bed(x,z){
        return physics.raycast({x,y:4,z},{x:0,y:-1,z:0},10,{ignored:[world.entity('2')]}).point.y;
    }
    start(){
        const road=world.entity('2').terrain;
        const ground=world.entity('50').terrain;
        const short=[{x:-14,y:0,z:21},{x:-14,y:0,z:5},{x:-15,y:0,z:-9}];
        const before=[this.bed(-12,14),this.bed(-8.5,14),this.bed(-4,14)];
        const rev=ground.state.revision;
        road.setRoad(short,7);
        if(this.bed(-12,14)!==before[0] || ground.state.revision!==rev)throw Error("implicit grade");
        if(!road.setRoad(short,7,{landscape:'50',shoulder:3,clearance:.15}))throw Error("grade");
        console.log("SINGLE "+JSON.stringify([...before,this.bed(-12,14),this.bed(-8.5,14),this.bed(-4,14)]));
        this.setup();
    }
'''+text[text.index('    setup(){'):]
    text=text[:text.index('        if(this.state.t===20)')]+'''        const t=this.state.t;
        const road=world.entity('2').terrain;
        const a=world.entity('50').terrain,b=world.entity('51').terrain;
        const grade={landscape:'50',neighbour:'51',shoulder:3,clearance:.15};
        const route='''+json.dumps(route)+''';
        if(t===3){
            const ra=a.state.revision,rb=b.state.revision;
            if(!b.surfaceBrush({x:12,y:0,z:-50},{kind:'raise',radius:3,strength:.1}))throw Error("busy setup");
            if(road.setRoad(route,7,grade)!==false || road.state.revision!==2 ||
               a.state.revision!==ra || b.state.revision!==rb)throw Error("busy grade");
            console.log("BUSY REJECT");
        }
        if(t===20){
            const ra=a.state.revision,rb=b.state.revision;
            const low=this.bed(-13,-18),high=this.bed(-3,-50);
            let errors=0;
            for(const options of [{landscape:'50'}, {...grade,clearance:-1}, {...grade,neighbour:'50'}]){
                try{road.setRoad(route,7,options);}catch(e){errors++;}
            }
            if(errors!==3 || road.state.revision!==2 || a.state.revision!==ra || b.state.revision!==rb ||
               this.bed(-13,-18)!==low || this.bed(-3,-50)!==high)throw Error("partial change");
            if(!road.setRoad(route,7,grade))throw Error("paired grade");
            console.log("PAIR "+JSON.stringify([low,high,a.state.revision-ra,b.state.revision-rb,road.state.revision]));
        }
        if(t===20 || t===150){
            const bed=[this.bed(-13,-17.9),this.bed(-13,-18),this.bed(-13,-18.1),this.bed(-3,-50)];
            const top=physics.raycast({x:-13,y:4,z:-18},{x:0,y:-1,z:0},10);
            console.log("CLEAR "+JSON.stringify([t,...bed,top.entity.id,top.point.y]));
        }
'''+text[text.index('        const car=world.entity'):]
    player.write_text(text)
    return project


def verify(log,cold=False):
    def read(label):
        return [json.loads(row) for row in re.findall(label+r' (\[[^\n]+?\])',log)]
    before,edge,outside,cut,blend,far=read('SINGLE')[0]
    assert before>.2 and abs(cut+.15)<.001 and cut+.01<blend<edge-.01 and outside==far,read('SINGLE')
    if not cold:
        assert 'BUSY REJECT' in log
        low,high,*changes=read('PAIR')[0]
        assert low<-.4 and high>0 and changes==[1,1,3],read('PAIR')
    else:
        assert not read('PAIR') and 'LOADED ' in log
    clear=read('CLEAR')
    assert [r[0] for r in clear]==([150] if cold else [20,150]),clear
    for t,*heights,owner,top in clear:
        assert max(abs(h+.15) for h in heights)<.001 and owner=='2' and abs(top)<.001,clear
    if not cold:return samples(log)
    tick=int(re.search(r'LOADED (\d+)',log)[1])
    assert 90<=tick<=130
    rows=[r for r in read('ROAD') if tick<r[0]<=450]
    assert len(rows)==30-tick//15
    return rows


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
            commands=(f'LOAD_SLOT test-grade-{api}-{size} 2\nWAIT_SERVICES save 30000 2\n' if cold else
                      f'SAVE_SLOT test-grade-{api}-{size} 55\nWAIT_SERVICES save 30000 55\n')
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
