"""Cross-face Workshop drive. Build one relocated export and reuse it for all cells."""
import argparse
import json
import math
import os
from pathlib import Path
import re
import shutil

from harbour import ROOT, CELLS, run, editor, player, records, timing


def make(root):
    src=ROOT/'projects/vehicle_v2_workshop'
    template=(ROOT/'projects/terrain_v2_planet_workshop/Scenes/highlands.judas').read_text()
    project=root/'Ridge.judasproj'
    shutil.copytree(src/'Assets',root/'Assets')
    project.write_text((src/'Vehicle_V2_Workshop.judasproj').read_text().replace('Vehicles V2 Workshop','Ridge'))
    scene=root/'Scenes/workshop.judas'
    scene.parent.mkdir()
    text=(src/'Scenes/workshop.judas').read_text()
    text=re.sub(r'^object (\d+) .*?^end\n',lambda m:m[0] if int(m[1]) in {1000,*range(100,200)} else '',
                text,flags=re.M|re.S)
    r=1024
    a=r/math.sqrt(2)
    z=23
    planet=dict(version=1,radius=r,collisionSpacing=.5,collisionRadius=10,maxLevel=10,
                maxTiles=384,maxResident=768,buildsPerFrame=24,morphSeconds=.08)
    text=text.replace('world-origin 0 0 0',f'world-origin 0 {a} {a}')
    text=text.replace('background-color .12 .2 .3','background-color .48 .67 .81')
    b=math.pi/4+z/r
    text=text.replace('position -14 1 12\n  rotation 1 0 0 0',
         f'position 0 {(r+1)*math.cos(b)-a} {(r+1)*math.sin(b)-a}\n  rotation {math.cos(b/2)} {math.sin(b/2)} 0 0')
    text+=re.sub(r' position -92.*',f' position 0 {-a} {-a}',re.search(r'^object 2 .*?^end\n',template,re.M|re.S)[0])
    text+=re.sub(r' planet.surface .*',lambda _:' planet.surface '+json.dumps(json.dumps(planet)),
                 re.search(r'^object 3 .*?^end\n',template,re.M|re.S)[0])
    scene.write_text(text)
    assets=root/'Assets/Scripts'
    layout=assets/'layout.js'
    cars=json.loads(layout.read_text().split('=',1)[1].strip().rstrip(';'))
    layout.write_text('export const vehicles='+json.dumps(cars[:1])+';\n')
    driver=assets/'workshop.js'
    text=driver.read_text().replace('import {world,input','import {console,physics,world,input')
    text=text.replace('restore(){this.start();','''restore(){this.start();
        console.log("RIDGE_RESUME "+JSON.stringify([this.state.tick,world.origin]));''')
    text=text.replace('    fixedUpdate(){','''    fixedUpdate(){
        const tick=this.state.tick=(this.state.tick??0)+1;
        const car=world.entity('100'),pos=car.transform.position;
        const p=world.toAbsolute(pos),radius=Math.hypot(p.x,p.y,p.z);
        const ready=world.entity('3').preparePlanetCollision(p);
        if(tick===142 || tick===298)world.requestOrigin({x:tick===142?512:-512,y:p.y,z:p.z});
        const tyres=wheelsOf(car).map(w=>w.wheel.state);
        const loaded=tyres.filter(s=>s.contact && s.normalForce>1);
        if(tick%15===0 || (tick>=50 && tick<=445 && loaded.length<4)){
            const base=world.entity('1105').transform.position;
            const q=world.toAbsolute(base);
            const r=Math.hypot(q.x,q.y,q.z);
            const up={x:q.x/r,y:q.y/r,z:q.z/r};
            const hit=physics.raycast({x:base.x+up.x*3,y:base.y+up.y*3,z:base.z+up.z*3},
                                      {x:-up.x,y:-up.y,z:-up.z},4);
            console.log("RIDGE "+JSON.stringify([tick,p.x,radius-1024,(p.z-p.y)/Math.sqrt(2),
                loaded.map(s=>s.contactEntityId),ready,hit?.entity?.id,r,world.origin,
                loaded.map(s=>{const pt=world.toAbsolute(s.point);return Math.hypot(pt.x,pt.y,pt.z)-1024;})]));
        }''')
    text=text.replace("input.axis('vehicle_throttle')","(tick>30 && tick<450?.62:0)")
    text=text.replace("input.held('vehicle_brake')","tick>=450")
    text=text.replace('Ramp ahead; rough strips on the right; loose crates on the left.',
        'Automatic seam crossing | Crossroads ahead | Two origin shifts')
    text=text.replace('W/S drive / brake; release + press to reverse | A/D steer | Space brake | 1–4 change vehicle | K/L save/load | R restart | Esc pause','Ridge test drive | K/L save/load | R restart | Esc pause')
    driver.write_text(text)
    return project


def author(build,out,api,size):
    project=make(out/'Review')
    env=dict(JUDAS_GRAPHICS=api,JUDAS_EDITOR_AUTOTEST=str(out/'edit'),JUDAS_EDITOR_AUTOTEST_COMMANDS='ridge')
    if size=='1920x1080':
        env['JUDAS_EDITOR_AUTOTEST_1080']='1'
    data=run(out,'edit',[build/'judas_editor',project],env)
    assert ('renderer=Vulkan' in data)==(api=='vulkan')
    assert 'FAIL' not in data and 'Ridge saved: PASS' in data and '[drawable] '+size in data,out
    saved=(project.parent/'Scenes/workshop.judas').read_text()
    revisions=re.findall(r'\[Ridge revision\] (\d+) ([a-f0-9]{64}) (\d+) nodes (\d+) faces',data)
    assert len(revisions)==6 and all(h in saved for _,h,_,_ in revisions)
    print(api,size,'saved',revisions,flush=True)


def verify(data):
    rows=records(data,'RIDGE')
    drive=[r for tick,r in rows.items() if 50<=tick<=445]
    assert len(drive)==26 and all(len(r[4])==4 and r[5] and r[6]=='1105' and abs(r[7]-1024.15)<.00015 for r in drive),drive
    assert all(.65<r[2]<1.05 and abs(r[1])<2 and all(.065<h<.1 for h in r[9]) for r in drive),drive
    assert drive[0][3]>19 and drive[-1][3]<-18 and set(i for r in drive for i in r[4])=={'1100','1101','1102'}
    assert len({str(r[8]) for r in drive})==3
    print('crossed',drive[0][3],drive[-1][3],'loaded, foundation support',drive[-1][7],flush=True)
    return rows


def inspect_seam(image):
    # The grass on either side is continuous. Isolated terrain-coloured
    # samples inside the asphalt expose a split paint edge or a bad weld.
    from PIL import Image
    import numpy as np
    a=np.asarray(Image.open(image)).astype(float)
    g=(a[:,:,1]>a[:,:,0]*1.25)&(a[:,:,1]>a[:,:,2]*1.13)
    holes=g[2:-2,2:-2]&~g[4:,2:-2]&~g[:-4,2:-2]&~g[2:-2,4:]&~g[2:-2,:-4]
    assert not holes.any(),(image,np.argwhere(holes)[:10]+2)


def gameplay(game,out,api,size):
    data=player(game,out,api,size,"fresh",f"""FRAMES 500
FRAME_SECONDS 0.016666667
SAVE_SLOT test-ridge 195
WAIT_SERVICES save 30000 196
SCREENSHOT 40 {out}/approach.png
SCREENSHOT 268 {out}/seam.png
SCREENSHOT 423 {out}/departure.png""")
    fresh=verify(data)
    inspect_seam(out/'seam.png')
    cold=player(game,out,api,size,"cold","""FRAMES 310
FRAME_SECONDS 0.016666667
LOAD_SLOT test-ridge 2
WAIT_SERVICES save 30000 2""")
    tick,origin=json.loads(re.search('JS: RIDGE_RESUME (.*)',cold)[1])
    assert tick==197 and origin==fresh[210][8]
    loaded=records(cold,"RIDGE")
    for t in range(210,451,15):
        assert fresh[t]==loaded[t],(t,fresh[t],loaded[t])


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('build',type=Path)
    p.add_argument('out',type=Path)
    p.add_argument('--cell',type=int,choices=range(4),default=0)
    p.add_argument('--part',choices=['author','editor','export','player','timing'],default='author')
    args=p.parse_args()
    build,out=args.build.resolve(),args.out.resolve()
    for k in ('CONFIG','DATA','CACHE','STATE'):
        os.environ[f'XDG_{k}_HOME']=str(out/k.lower())
    api,size=CELLS[args.cell]
    project=out/'Review/Ridge.judasproj'
    cell=out/(api+size)
    if args.part=='author':
        author(build,out,api,size)
    elif args.part=='editor':
        verify(editor(build,cell,project,api,size))
    elif args.part=='export':
        run(out,'export',[build/'judas_export','--native',project,out/'full'])
        (out/'full').rename(out/'relocated')
    else:
        hidden=out/'hidden'
        project.parent.rename(hidden)
        try:
            cell.mkdir(exist_ok=True)
            if args.part=='player':
                gameplay(out/'relocated',cell,api,size)
            elif args.part=='timing':
                verify(timing(out/'relocated',cell,api,size,"""FRAMES 557
PRESENT_ALL
FRAME_SECONDS 0.016666667"""))
        finally:
            hidden.rename(project.parent)


if __name__=='__main__':
    main()
