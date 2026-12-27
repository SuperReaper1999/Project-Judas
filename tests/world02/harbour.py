"""Guarded desktop authoring / cold consumer gate. Use a fresh output directory."""
import argparse
import hashlib
import itertools
import json
import math
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE.parent/'water_review'))
from desktop import ROOT, CELLS, run, editor, player, records


def make(root,corner=False):
    template = ROOT/'projects/terrain_v2_planet_workshop'
    scripts = root/'Assets/scripts'
    scripts.mkdir(parents=True)
    script=(HERE/'harbour.js').read_text()
    if corner: script=script.replace('const corner=false;', 'const corner=true;')
    (scripts/'explorer.js').write_text(script)
    shutil.copyfile(template/'Assets/scripts/explorer.js.judasmeta',scripts/'explorer.js.judasmeta')
    shutil.copytree(template/'Assets/fonts',root/'Assets/fonts')
    shutil.copytree(HERE.parent/'water_review/Assets/ui',root/'Assets/ui')
    project = root/'Harbour.judasproj'
    text=(template/'terrain_v2_planet_workshop.judasproj').read_text()
    text=text.replace('Terrain V2 — Planetary Workshop','World Workshop — Harbour')
    text=text.replace('advanced-fluid-dynamics "false"', 'basic-water "true"\nwater-swimming "true"\nadvanced-fluid-dynamics "false"')
    actions=json.loads(re.search(r'input-map (.*)',text)[1])
    actions=actions.replace('1 22 ','1 24 ',1)+' "dive" 0 1 "key:Q" 1 0 "view" 0 1 "key:V" 1 0'
    text=re.sub(r'input-map .*',lambda _: 'input-map '+json.dumps(actions),text)
    project.write_text(text.replace('highlands.judas','Harbour.judas'))
    path=root/'Scenes/Harbour.judas'
    path.parent.mkdir()
    text=(template/'Scenes/highlands.judas').read_text()
    text=re.sub(r'^object 1 .*?^end\n','',text,flags=re.M|re.S)
    text=text.replace('Terrain V2 — Planetary Highlands','Harbour').replace('Planetary source','World')
    text=text.replace('bd7a9cddb5b85ee03930a88f173acc8b','c0ac0000000000000000000000000005').replace('"game_ui"','"review"')
    z=16384/math.sqrt(3 if corner else 2)
    y=z if corner else 0
    text=re.sub(' world-origin .*',f' world-origin {z} {y} {z}',text)
    text=re.sub(r' position -92.*',f' position {-z} {-y} {-z}',text).replace('sphere 10000','sphere 32000')
    a,b=math.cos(math.pi/8),math.sin(math.pi/8)
    tilt=math.acos(1/math.sqrt(3)) if corner else math.pi/2
    c,d=math.cos(tilt/2),math.sin(tilt/2)
    start='1.6 14 1.6'
    if corner:
        x=(2.3*math.sin(tilt)-14*math.cos(tilt))/math.sqrt(2)
        start=f'{x} {2.3*math.cos(tilt)+14*math.sin(tilt)} {x}'
    text=re.sub(r' position 0.055.*\n rotation .*',f' position {start}\n rotation {a*c} {a*d} {b*c} {-b*d}',text)
    text=re.sub(r' sun-direction .*',' sun-direction 0.82 0.65 0.14',text)
    planet=dict(version=1,radius=16384,collisionSpacing=.5,collisionRadius=9,maxLevel=12,
                maxTiles=384,maxResident=768,buildsPerFrame=24,morphSeconds=.08)
    path.write_text(re.sub(' planet.surface .*',lambda _:' planet.surface '+json.dumps(json.dumps(planet)),text))
    return project


def author(build,out,api,size):
    project=make(out/'Review')
    env=dict(JUDAS_GRAPHICS=api,JUDAS_EDITOR_AUTOTEST=str(out/'edit'),JUDAS_EDITOR_AUTOTEST_COMMANDS='harbour')
    if size=='1920x1080':
        env['JUDAS_EDITOR_AUTOTEST_1080']='1'
    data=run(out,'edit',[build/'judas_editor',project],env)
    assert ('renderer=Vulkan' in data)==(api=='vulkan')
    assert 'FAIL' not in data and 'saved Harbour: PASS' in data and '[drawable] '+size in data,out
    saved=(project.parent/'Scenes/Harbour.judas').read_text()
    revisions=re.findall(r'\[Harbour revision\] (\d+) ([a-f0-9]{64}) (\d+) nodes (\d+) faces',data)
    assert len(revisions)==4 and all(h in saved for _,h,_,_ in revisions)
    print('Authored',api,size,revisions,flush=True)
    return project


def check_ground(out):
    from PIL import Image
    # The overview is entirely ground. In the other four fixed views the
    # horizon stays above 40% of the frame. Check *isolated* clear pixels,
    # including single-pixel cracks on a coarse/fine boundary.
    sky = (122,171,207)
    for label in ['road','shore','bank','swim','overview']:
        with Image.open(out/(label+'.png')) as raw:
            image=raw.convert('RGB')
            if label=='road':
                assert image.getpixel((2,2))==sky, 'recheck fixture sky colour'
            y=0 if label=='overview' else round(.40*image.height)
            region=image.crop((0,y,image.width,image.height))
            count=sum(n for n,color in region.getcolors(region.width*region.height) if color==sky)
            assert count==0, (out,label,count,'clear pixels inside solid ground')


def gameplay(game,out,api,size):
    route = f"""FRAMES 1000
FRAME_SECONDS 0.016666667
AXIS move_y 1 40 999
ACTION origin_shift 1 110 111
ACTION view 1 205 206
ACTION view 1 310 311
SAVE_SLOT test-harbour 568
WAIT_SERVICES save 30000 568
SCREENSHOT 36 {out}/shore.png
SCREENSHOT 183 {out}/road.png
SCREENSHOT 270 {out}/overview.png
SCREENSHOT 590 {out}/swim.png
SCREENSHOT 949 {out}/bank.png"""
    fresh = records(player(game,out,api,size,"walk",route),'HARBOUR')
    assert fresh[90][4] and fresh[90][6]==3
    assert fresh[90][7]!=fresh[150][7]
    assert any(row[4] and row[6]==101 for row in fresh.values())
    assert any(row[5]>.45 and not row[4] for row in fresh.values())
    assert fresh[990][4] and fresh[990][3]>23 and not fresh[990][5]
    # Walk along the exact seam across the road. The sloping oval bank
    # deflects the motor laterally on the way out of the water.
    assert all(abs(row[1])<.01 for tick,row in fresh.items() if 30<=tick<=330)
    assert all(row[8] for tick,row in fresh.items() if tick>30)
    revisions = re.findall(r'\[Harbour revision\] \d+ ([a-f0-9]{64})', (game.parent/'edit.log').read_text())
    slot=next((out/'data').rglob('test-harbour.save')).read_bytes()
    assert len(revisions)==4 and all(h.encode() in slot for h in revisions)
    cold = player(game,out,api,size,"cold","""FRAMES 450
FRAME_SECONDS 0.016666667
LOAD_SLOT test-harbour 2
WAIT_SERVICES save 30000 2
AXIS move_y 1 1 449""")
    tick,origin=json.loads(re.search('JS: HARBOUR_RESTORE (.*)',cold)[1])
    assert 568<=tick<=569 and origin==fresh[600][7]
    loaded=records(cold,'HARBOUR')
    assert loaded[600][5]>.45 and loaded[990][4] and loaded[990][3]>23
    for t in range(600,991,30):
        assert fresh[t]==loaded[t], (out,t,fresh[t],loaded[t])
    check_ground(out)
    print("Walked, rebased, crossed road, swam and cold resumed",api,size,flush=True)


def timing(game,out,api,size,route):
    # Every frame is presented. Screenshots and save service waits are on
    # the functional route only. Preserve intervals including every hitch.
    f=out/'timing.route'
    f.write_text(route+f"\nEXPECT_VIEWPORT {size.replace('x',' ')} 25\n")
    env=dict(JUDAS_ENGINE_ROOT=str(game/'engine'), JUDAS_GRAPHICS=api,
             JUDAS_TEST_SCRIPT=str(f), JUDAS_WINDOW_SIZE=size, XDG_DATA_HOME=str(out/'data'))
    # The frame trace uses stderr, script telemetry uses buffered stdout.
    # Combining descriptors can insert a trace line in the middle of a JSON row.
    log,trace=out/'timing.log',out/'timing.trace'
    with log.open('w') as stream, trace.open('w') as frames:
        subprocess.run(['/usr/bin/time','-v',game/'judas'],cwd=game,check=True,
                       env={**os.environ,'SDL_AUDIODRIVER':'dummy',**env},
                       stdout=stream,stderr=frames,timeout=240)
    data=log.read_text()+'\n'+trace.read_text()
    for failure in ('Grid water paused','Script error','Shader compile error','Grid water rendering failed'):
        assert failure not in data,(log,failure)
    assert "GTX 970" in data and ("created Vulkan device" in data)==(api=='vulkan')
    rows=[dict(re.findall(r'(\w+)=([-.0-9]+)',line)) for line in data.splitlines() if '[HarnessPresent]' in line]
    assert len(rows)>500 and all(int(r['frame'])==i for i,r in enumerate(rows))
    active=rows[-500:]
    t=[float(r['intervalMs']) for r in active]
    counts=[sum(v>x for v in t) for x in [8.33,16.67]]
    streaks=[max((len(list(g)) for k,g in itertools.groupby(t,lambda v:v>x) if k),default=0) for x in [8.33,16.67]]
    p=[sorted(t)[math.ceil(len(t)*x)-1] for x in [.5,.95,.99,1.]]
    info=json.loads((game/'BUILD_PROVENANCE.json').read_text())['runtime']
    report=dict(renderer=api,size=size,hardware='GTX 970',n=len(t),p50_p95_p99_max=p,
                misses=counts,longest=streaks,frame=t.index(max(t))+len(rows)-500,
                startupMax=max(float(r['activeMs']) for r in rows[:-500]),warmup=len(rows)-500,
                minTriangles=min(int(r['triangles']) for r in active),steps=sum(int(r['steps']) for r in active),
                discarded=sum(float(r['discarded']) for r in active),
                peakMiB=round(int(re.search(r'Maximum resident set size .*: (\d+)',data)[1])/1024,2),
                sha256=hashlib.sha256((game/'judas').read_bytes()).hexdigest(),
                route=hashlib.sha256(f.read_bytes()).hexdigest(),source=info)
    assert report['minTriangles'] and report['steps']==500 and report['discarded']==0
    (out/'timing.json').write_text(json.dumps(report,indent=2)+'\n')
    print(api,size,'500 presentations',p,counts,streaks,report['peakMiB'],flush=True)
    return data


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
    project=out/'Review/Harbour.judasproj'
    if args.part=='author':
        author(build,out,api,size)
    elif args.part=='editor':
        cell=out/(api+size)
        cell.mkdir(exist_ok=True,parents=True)
        (cell/'run.0.walk').touch()
        data=editor(build,cell,project,api,size)
        rows=records(data,'HARBOUR')
        assert rows[420][4] and rows[420][6]==3 and rows[420][8] and rows[420][3]>4
        assert any(row[4] and row[6]==101 for row in rows.values())
        assert not rows[600][4] and rows[600][5]>.45
    elif args.part=='export':
        run(out,'export',[build/'judas_export','--native',project,out/'full'])
        (out/'full').rename(out/'relocated')
    else:
        hidden=out/'hidden'
        project.parent.rename(hidden)
        try:
            cell=out/(api+size)
            cell.mkdir(exist_ok=True)
            if args.part=='player':
                gameplay(out/'relocated',cell,api,size)
            elif args.part=='timing':
                data=timing(out/'relocated',cell,api,size,"""FRAMES 657
PRESENT_ALL
FRAME_SECONDS 0.016666667
AXIS move_y 1 40 656
ACTION origin_shift 1 110 111""")
                rows=records(data,'HARBOUR')
                assert rows[180][6]==101 and rows[600][5]>.45
        finally:
            hidden.rename(project.parent)


if __name__=='__main__':
    main()
