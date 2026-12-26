"""Opt-in earthworks with the powered Vehicles Workshop car and two real landscapes."""
import json
import os
from pathlib import Path
import re
import subprocess
import sys

from test_runtime_road import ROOT, assets, prepare as road_fixture, samples


def prepare(out,banked=False):
    project=road_fixture(out)
    scene=project.parent/'Scenes/workshop.judas'
    original=(ROOT/'projects/vehicle_v2_workshop/Scenes/workshop.judas').read_text()
    tile=re.search(r'^object 50 .*?^end\n',original,re.M|re.S)[0]
    pair=tile.replace('62 0 -25','-10 -0.55 14')+tile.replace('62 0 -25','-10 -0.55 -50').replace('object 50 ','object 51 ')
    scene.write_text(scene.read_text().replace('object 2 "',pair+'object 2 "'))
    player=project.parent/'Assets/Scripts/workshop.js'
    text=player.read_text()
    route=json.loads(re.search(r'road.setRoad\((\[\{"x".*?\]),7\);',text)[1])[:-1]
    if banked:
        for point,y,bank in zip(route,[0,0,.55,1.15,0,-.35],[0,0,-2,-4,0,0],strict=True):
            point.update(y=y,bank=bank)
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
    if banked:
        text=text.replace('            const bed=[',"""            let rejected=0;
            const rev=road.state.revision;
            for(const point of [{x:-14,y:3,z:5,bank:36},{x:-14,y:3,z:5,bank:'bad'},{x:-14,y:60,z:5}]){
                try{road.setRoad([route[0],point,route[2]],7);}catch(e){rejected++;}
            }
            if(rejected!==3 || rev!==road.state.revision)throw Error("invalid edit replaced road");
            const probes=[];
            for(const [cx,z] of [[-15,-8],[-13.5,-17.9],[-13.5,-18],[-13.5,-18.1],[-12,-23],[-7,-40]]){
                for(const dx of [-3,0,3]){
                    const x=cx+dx;
                    const hit=physics.raycast({x,y:4,z},{x:0,y:-1,z:0},10);
                    if(hit.entity.id!=='2')throw Error("deck missing");
                    probes.push([hit.point.y,hit.point.y-this.bed(x,z)]);
                }
            }
            console.log("BANK "+JSON.stringify(probes));
            const bed=[""")
    player.write_text(text)
    return project


def verify_world(path):
    # A readable HUD, valid wheel telemetry and submitted triangles can all
    # survive a completely black colour pass. Sample below the HUD.
    from PIL import Image
    with Image.open(path) as image:
        world=image.convert('RGB').resize((160,90)).crop((0,25,160,90))
    grass=car=asphalt=0
    for y in range(world.height):
        for x in range(world.width):
            r,g,b=world.getpixel((x,y))
            grass += g>max(30,r*1.1,b*1.1)
            car += g>max(50,2*r) and 2*r<b<1.3*g
            asphalt += 10<r<35 and r<=g<=b<40
    assert grass>500 and car>30 and asphalt>500,(path,grass,car,asphalt)


def verify(log,cold=False,banked=False):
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
    if banked:
        probes=[json.loads(row) for row in re.findall(r'BANK (\[\[.*?\]\])',log)]
        assert len(probes)==len(clear) and probes[0]==probes[-1],probes
        section=probes[-1]
        assert len(section)==18 and all(.1499<=gap<.35 for _,gap in section),section
        assert section[6][0]-section[8][0]>.25 and section[13][0]>1 and abs(section[16][0])<.01,section
        tick=int(re.search(r'LOADED (\d+)',log)[1]) if cold else 0
        rows=[r for r in read('ROAD') if tick<r[0]<=450]
        assert [r[0] for r in rows]==list(range((tick//15+1)*15,451,15)),rows
        assert all(r[4]==4 for r in rows),rows
        crest=max(rows,key=lambda r:r[2])
        assert crest[2]>1.8 and rows[0][2]<1 and rows[-1][2]<crest[2]-.5 and rows[-1][3]<-32,rows
        return rows
    for t,*heights,owner,top in clear:
        assert max(abs(h+.15) for h in heights)<.001 and owner=='2' and abs(top)<.001,clear
    if not cold:return samples(log)
    tick=int(re.search(r'LOADED (\d+)',log)[1])
    assert 90<=tick<=130
    rows=[r for r in read('ROAD') if tick<r[0]<=450]
    assert len(rows)==30-tick//15
    return rows


def main(build,out,banked=False,prepare=prepare,verify=verify,check_image=verify_world,extra_frames=()):
    out.mkdir()
    project=prepare(out,banked)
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
    bank_sample=None
    for api,size in cases:
        name='editor-'+api+size
        for suffix in ['0.play','0.drive','0.resident','0.capture','1.quit']:
            (out/(name+'.'+suffix)).touch()
        extra={'JUDAS_EDITOR_AUTOTEST_1080':'1'} if size=='1920x1080' else {}
        log=launch(name,[build/'judas_editor',project],JUDAS_EDITOR_AUTOTEST=str(out/name),
                   JUDAS_EDITOR_AUTOTEST_PLAY_SIZE='1',JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1',
                   JUDAS_GRAPHICS=api,**extra)
        assert 'finished 0' in log and 'diagnostics=0' in log
        rows=verify(log,False,banked)
        if banked:
            probe=re.findall(r'BANK (\[\[.*?\]\])',log)[-1]
            if bank_sample is None:bank_sample=probe
            assert probe==bank_sample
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
            captures = sorted({5, 90, 175}.union(extra_frames if not cold else ()))
            route.write_text('FRAMES 231\nENTITY 100\nFRAME_SECONDS 0.033333333\nPRESENT_ALL\n'+commands+
                             'EXPECT_VIEWPORT '+size.replace('x',' ')+' 30\n'+
                             ''.join(f'SCREENSHOT {i} {out}/{name}-{i}.png\n' for i in captures))
            log=launch(name,[game/'judas'],JUDAS_ENGINE_ROOT=str(game/'engine'),JUDAS_TEST_SCRIPT=str(route),
                       JUDAS_WINDOW_SIZE=size,JUDAS_GRAPHICS=api)
            for frame in (5,90,175):
                check_image(out/f"{name}-{frame}.png")
            rows=verify(log,cold,banked)
            if banked:assert re.findall(r'BANK (\[\[.*?\]\])',log)[-1]==bank_sample
            assert rows==baseline[-len(rows):],(rows[-1],baseline[-1])
            print(name,'matched',flush=True)


if __name__=='__main__':
    main(Path(sys.argv[1]).resolve(),Path(sys.argv[2]).resolve(),'--banked' in sys.argv[3:])
