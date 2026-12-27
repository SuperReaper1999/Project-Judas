"""Through a four-patch bore. Real floor, roof and daylight; no scripted transforms."""
import argparse
import math
import json
import os
from pathlib import Path
import re
from harbour import CELLS,run,editor,player,records,make,timing


def fixture(project):
    make(project.parent)
    scene=project.parent/'Scenes/Harbour.judas'
    n=1024/math.sqrt(2)
    s=re.sub(' world-origin .*',f' world-origin {n} 0 {n}',scene.read_text())
    s=re.sub(' position -11585.*',f' position {-n} 0 {-n}',s)
    s=s.replace(' position 1.6 14 1.6',f' position {-12.4/math.sqrt(2)} -.47 {15.6/math.sqrt(2)}')
    planet=dict(version=1,radius=1024,collisionSpacing=.5,collisionRadius=9,maxLevel=10,
                maxTiles=512,maxResident=1024,buildsPerFrame=24,morphSeconds=.08,
                patches=[dict(direction=[1,0,1],extent=9.5,resolution=3,heights=[6]*9)])
    scene.write_text(re.sub(' planet.surface .*',lambda _:' planet.surface '+json.dumps(json.dumps(planet)),s))
    script=project.parent/'Assets/scripts/explorer.js'
    s=script.read_text().replace('mul(up0,16384)','mul(up0,1024)').replace('yaw:Math.PI,pitch:-.22','yaw:-Math.PI/2,pitch:0')
    s=s.replace('  this.prepare();\n }\n camera(pose)', ' }\n camera(pose)')
    # The base planet can spend several calls preparing the next ring.
    # Record readiness separately from actual support on the cave patches.
    s=s.replace('  if(s.tick%30===0){',"""  this.prepare();
  if(!this.ready)console.log('RING_WAIT '+s.tick);
  if(s.tick%30===0 || (s.tick>65 && s.tick<580 && !state.supported)){""")
    s=s.replace('   const row=',"""   const roof=physics.raycast(pose.position,up,8,{ignored:[this.entity]});
   const row=""").replace('world.origin,this.ready]','world.origin,this.ready,roof?Number(roof.entity.id):0,roof?.distance,hit?.distance]')
    s=s.replace('Cross the road and swim to the far bank.','Walk through the ridge to the other side.').replace("'Harbour'","'Tunnel'")
    script.write_text(s)


def crossing(data):
    rows=records(data,'HARBOUR')
    walk=[r for t,r in rows.items() if 70<=t<580]
    assert len(walk)==17 and all(r[4] and r[6]>=100 and not r[5] for r in walk),walk
    waits=set(map(int,re.findall('JS: RING_WAIT ([0-9]+)',data)))
    # Two new immutable cooks per request, up to 128 in the bounded ring.
    assert all(any(t+i not in waits for i in range(65)) for t in waits)
    assert rows[630][8] and rows[60][8]
    print('preparing ring at',sorted(waits),flush=True)
    inside=[r for r in walk if abs(r[1])<2.1]
    assert len(inside)>=2 and all(r[9]>=100 and 2.5<r[10]<4.5 for r in inside),inside
    assert all(0.5<r[11]<1.35 and -.1<r[2]<1.45 for r in walk)
    assert walk[0][1]<-10 and walk[-1][1]>10 and not walk[0][9] and not walk[-1][9]
    assert len({r[6] for r in walk})>=2 and rows[630][1]>14
    print('daylight / roof / daylight',walk[0][1],walk[-1][1],inside,flush=True)
    return rows


def inspect_images(cell):
    from PIL import Image
    sky=(122,171,207)
    for name in ('ridge','peak','exit','overview'):
        with Image.open(cell/(name+'.png')) as raw:
            im=raw.convert('RGB')
            w,h=im.size
            if name in ('ridge','peak'):
                # Daylight straight ahead, actual rock beside the opening.
                assert im.getpixel((w//2,int(.45*h)))==sky
                assert im.getpixel((int(.32*w if name=='ridge' else .23*w),int(.45*h)))!=sky
            # The entire lower strip (and whole overhead shot) must be solid.
            y=0 if name=='overview' else round(.57*h)
            ground=im.crop((0,y,w,h))
            assert not any(c==sky for _,c in ground.getcolors(w*h)),(cell,name,'crack')


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build',type=Path)
    parser.add_argument('out',type=Path)
    parser.add_argument('--cell',type=int,choices=range(4),default=0)
    parser.add_argument('--part',choices=['author','editor','export','player','timing'],default='author')
    args=parser.parse_args()
    build,out=args.build.resolve(),args.out.resolve()
    api,size=CELLS[args.cell]
    for k in ('CONFIG','DATA','CACHE','STATE'):
        os.environ[f'XDG_{k}_HOME']=str(out/k.lower())
    project=out/'Review/Harbour.judasproj'
    cell=out/(api+size)
    stage=out/'relocated'
    if args.part=='author':
        fixture(project)
        env=dict(JUDAS_GRAPHICS=api,JUDAS_EDITOR_AUTOTEST=str(out/'edit'),JUDAS_EDITOR_AUTOTEST_COMMANDS='tunnel')
        if size=='1920x1080':
            env['JUDAS_EDITOR_AUTOTEST_1080']='1'
        data=run(out,'edit',[build/'judas_editor',project],env)
        assert ('renderer=Vulkan' in data)==(api=='vulkan') and '[drawable] '+size in data
        assert 'FAIL' not in data and 'Tunnel saved: PASS' in data,out
        from PIL import Image
        with Image.open(out/'edit.cut.png') as raw:
            im=raw.convert('RGB')
            region=im.crop((round(.34*im.width),round(.30*im.height),round(.57*im.width),round(.76*im.height)))
            # Neutral surrounding hillside and real shaded tunnel mouths.
            lum=region.convert('L')
            lo,hi=lum.getextrema()
            assert lo<55 and sum(lum.histogram()[125:])<.01*region.width*region.height,(lo,hi)
        scene=(project.parent/'Scenes/Harbour.judas').read_text()
        assert scene.count('terrain.planet 3')==4
        print('Excavated four patches',api,size,flush=True)
    elif args.part=='editor':
        cell.mkdir(exist_ok=True,parents=True)
        (cell/'run.0.walk').touch()
        crossing(editor(build,cell,project,api,size))
    elif args.part=='export':
        run(out,'export',[build/'judas_export','--native',project,out/'full'])
        (out/'full').rename(stage)
    else:
        cell.mkdir(exist_ok=True,parents=True)
        hidden=out/'hidden'
        project.parent.rename(hidden)
        try:
            route="""FRAMES 657
FRAME_SECONDS 0.016666667
AXIS move_y 1 40 656
ACTION origin_shift 1 110 111"""
            if args.part=='timing':
                crossing(timing(stage,cell,api,size,route+'\nPRESENT_ALL'))
                return
            fresh=crossing(player(stage,cell,api,size,'walk',route+f"""
SCREENSHOT 80 {cell}/ridge.png
SCREENSHOT 313 {cell}/peak.png
ACTION view 1 564 565
SCREENSHOT 557 {cell}/exit.png\nSCREENSHOT 585 {cell}/overview.png
SAVE_SLOT test-tunnel 312
WAIT_SERVICES save 30000 312"""))
            inspect_images(cell)
            assert fresh[90][7]!=fresh[150][7] and fresh[300][9] and fresh[330][9]
            cold=records(player(stage,cell,api,size,'cold',"""FRAMES 347
FRAME_SECONDS 0.016666667
LOAD_SLOT test-tunnel 2
WAIT_SERVICES save 30000 2
AXIS move_y 1 1 346
ACTION view 1 254 255"""),'HARBOUR')
            for t in range(330,631,30):
                assert fresh[t]==cold[t],(t,fresh[t],cold[t])
            print(api,size,"11 exact cold samples after rebase / roof crossing",flush=True)
        finally:
            hidden.rename(project.parent)


if __name__=='__main__':
    main()
