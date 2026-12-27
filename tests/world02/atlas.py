"""Atlas. One editable WORLD-02 workshop. Use --part author once to create it."""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import re
import subprocess
import tempfile

from harbour import CELLS,ROOT,run,editor,player,records,make,timing
HERE=Path(__file__).resolve().parent


def prepare(project):
    root=project.parent
    old=make(root)
    travel_card(root)
    text=old.read_text().replace('World Workshop — Harbour','Atlas — Three settlements')
    text=text.replace('advanced-fluid-dynamics "false"','advanced-fluid-dynamics "true"')
    keys=json.loads(re.search(r'input-map (.*)',text)[1])
    assert '1 24 ' in keys
    keys=re.sub(r' "mode_(dig|raise|lower|paint)" 0 1 "key:[1-4]" 1 0', '', keys)
    assert 'mode_' not in keys
    for k,name in zip('123F',['harbour','highlands','coast','pulse']):
        keys+=f' "{name}" 0 1 "key:{k}" 1 0'
    text=re.sub(r'input-map .*',lambda _:'input-map '+json.dumps(keys),text)
    old.write_text(text.replace('Harbour.judas','Atlas.judas'))
    old.rename(project)
    path=root/'Scenes/Harbour.judas'
    scene=path.read_text().replace('ambient 0.34 0.39 0.45','ambient 0.53 0.54 0.60')
    settings=json.loads(json.loads(re.search(' planet.surface (.*)',scene)[1]))
    # Two nearly flat building sites, a natural curved shoreline at -30/180.
    k=math.pi*(12-.5)/(16384*(math.sqrt(.75)-.5))
    settings['bands']=[dict(amplitude=a,wave=[b,b,-b]) for a,b in [(9,k),(-4.5,2*k)]]
    scene=re.sub(' planet.surface .*',lambda _:' planet.surface '+json.dumps(json.dumps(settings)),scene)
    scene=scene.replace('Harbour','Atlas').replace('Explorer','Atlas travel')
    scene=re.sub(' world-origin .*',' world-origin 11776 0 11776',scene)
    scene=re.sub(' position -11585.*',' position -11776 0 -11776',scene)
    # The controller stays resident. The player motor lives only on the current chart.
    motor={name:json.loads('['+value.replace(' ', ',')+']') for name,value in
           re.findall(r'^ +(motor\.\S+) (.*)$',scene,re.M)}
    assert len(motor)>10
    traveller=json.loads((ROOT/'projects/physics_stress_lab/Assets/prefabs/box.judasprefab').read_text())
    obj=traveller['data']['objects'][0]
    obj['name']='Explorer'
    obj['fields']={k:v if len(v)>1 else v[0] for k,v in motor.items()}
    obj['fields'].update(position=[0,0,0],rotation=[1,0,0,0],scale=[1,1,1])
    prefab=root/'Assets/Explorer.judasprefab'
    prefab.write_text(json.dumps(traveller,indent=2)+'\n')
    prefab.with_suffix('.judasprefab.judasmeta').write_text(
        'JudasAssetMeta 1\nid "abc20000000000000000000000000001"\ntype prefab\nsource "Atlas traveller"\n')
    scene=re.sub(r'^ +motor\..*\n','',scene,flags=re.M)
    scene=re.sub(' position 1.6 14 1.6\n rotation .*',' position 0 0 0\n rotation 1 0 0 0',scene)
    path.write_text(scene)
    path.rename(root/'Scenes/Atlas.judas')
    script=root/'Assets/scripts/explorer.js'
    shared=script.read_text()
    mathlib=shared[shared.index('const add='):shared.index('const corner=')]
    swim=shared[shared.index('  const h=qm(local,axis'):shared.index('  if(s.tick%30')]
    script.write_text((HERE/'atlas.js').read_text().replace('// harbour:math',mathlib).replace('// harbour:swim',swim))


def travel_card(root):
    # A small scene-UI overlay for an explicit long-distance journey.
    # Keep the ordinary editor controls and the same packaged font.
    doc=root/'Assets/ui/review.judasui'
    font='41414141414141414141414141414103'
    def element(name,parent,kind,anchors,rect,style,color='1 1 1 1',font_size=20,text=''):
        return (f'"{name}" "{parent}" {kind} 0 1 1 0 0 0 {anchors} {rect} '
                f'0 0 0 0 0 0 0 0 {style} {color} 8 {font_size} 0 0 1 "{text}" "" "{font}"\n')
    lines=doc.read_text().replace('1280 720 1 1 1 4','1280 720 1 1 0 9').replace('1    Wading beach','Atlas')
    lines+=element('transit','canvas',1,'0 0 1 1','0 0 0 0 0 0 0 0 0 0','0.034 0.094 0.118 1')
    centre='.5 .5 .5 .5'
    clear='0 0 0 0'
    lines+=element('rule','transit',1,centre,'-250 -66 3 132 0 0 0 0 0 0','0.46 0.89 0.79 1')
    lines+=element('bearing','transit',2,centre,'-220 -70 460 30 0 0 0 0 0 0',clear,'.56 .90 .82 1',18,'ATLAS')
    lines+=element('place','transit',2,centre,'-220 -36 580 60 0 0 0 0 0 0',clear,'1 1 1 1',38,'Harbour')
    lines+=element('progress','transit',2,centre,'-220 35 560 35 0 0 0 0 0 0',clear,'.72 .82 .86 1',18,'Preparing local terrain')
    doc.write_text(lines)


def landmarks(project):
    # The editor has just authored the actual geographic features. Give
    # the three foundations recognisable visual children in local metres.
    # The solid foundations remain the only building collision.
    scene=project.parent/'Scenes/Atlas.judas'
    text=scene.read_text()
    # Give ordinary hierarchy selections distinct names without altering
    # their stable references, transforms, stamps or revisions.
    for identifier,name in [(100,'Pulse pond'),(101,'Harbour road'),(102,'Quiet pond'),
                            (103,'Highlands crossing'),(104,'Exit road'),(105,'Entry road')]:
        text,n=re.subn(fr'^object {identifier} "[^"]+"',f'object {identifier} "{name}"',text,flags=re.M)
        assert n==1
    counter=int(re.search('  next-id ([0-9]+)',text)[1])
    first=counter
    def box(name,x,y,z,hx,hy,hz,color,slope=0):
        nonlocal counter,text
        c,s=math.cos(slope/2),math.sin(slope/2)
        text+=f"""
object {counter} "{name}"
  parent {base}
  position {x} {y} {z}
  rotation {c} 0 0 {s}
  scale 1 1 1
  render box
  render.half-extents {hx} {hy} {hz}
  render.radius 0.5
  render.color {color}
  render.alpha 1
  render.secondary-color 0.8 0.8 0.8
  render.secondary-alpha 1
  render.mesh-asset ""
  render.texture-asset ""
end
"""
        counter+=1
    wood='.55 .34 .19'
    cream='.98 .89 .67'
    iron='.18 .24 .29'
    for base,label,paint in [(109,'Quay shelter','.10 .69 .72'),
                             (106,'Hill station','.95 .42 .16'),
                             (107,'Coast lookout','.97 .22 .18')]:
        text=text.replace(f'object {base} "Building foundation"',f'object {base} "{label}"')
        assert f'object {base} "{label}"' in text
        if base==107:
            for i in range(5):
                span=1.43-i*.11
                box('Beacon band',0,1.15+2*i,0,span,1,span,paint if i%2 else cream)
            box('Gallery',0,10.28,0,1.65,.16,1.65,iron)
            box('Lantern',0,11.2,0,.88,.85,.88,'1 .80 .33')
            box('Crown',0,12.17,0,1.23,.17,1.23,paint)
            box('Aerial',0,13,0,.08,.8,.08,iron)
        else:
            for side in (-1,1):
                for end in (-1,1):
                    box('Timber column',side*3.2,1.86,end*2.23,.16,1.71,.16,wood)
                box('Fascia',side*3.3,3.45,0,.15,.23,2.88,cream)
                pitch=.38 if base==106 else .19
                box('Canopy',side*1.8,3.68+1.8*math.tan(pitch),0,1.84/math.cos(pitch),.15,3,paint,-side*pitch)
                box('Rafter',0,3.36,side*2.25,3.27,.14,.14,iron)
            if base==106:
                box('Signal mast',0,6,0,.1,2.1,.1,iron)
                box('Pennant',1.24,7.6,0,1.2,.47,.045,paint)
            else:
                for i in range(7):
                    box('Striped valance',i-3,3.12,-2.8,.5,.25,.09,paint if i%2 else cream)
    scene.write_text(text.replace(f'  next-id {first}\n',f'  next-id {counter}\n'))


def inspect_cross(out):
    from PIL import Image
    # Fixed editor layouts. Sample inside both arms of the distant junction
    # at two zoom levels and verify actual vegetation on either side.
    for view in ('highlands','junction'):
        with Image.open(out/f'edit.{view}.png') as im:
            image=im.convert('RGB')
        wide=view=='highlands'
        if image.size==(1280,720):
            boxes=[(598,302,611,511),(575,391,625,403)] if wide else [(581,139,674,690),(440,345,805,456)]
        else:
            assert image.size==(1920,1080)
            boxes=[(919,419,937,710),(880,568,973,584)] if wide else [(885,198,1044,1010),(671,505,1261,633)]
        def green(box):
            crop=image.crop(box)
            counts=crop.getcolors(crop.width*crop.height)
            return sum(n for n,(r,g,b) in counts if g-r>20 and g-b>14)
        assert green((360,232,410,282))>2300, (out,view,'vegetation reference')
        for box in boxes:
            assert green(box)==0, (out,view,box,green(box),'terrain through deck')
            colours=image.crop(box).getcolors(1000000)
            assert sum(n for n,(r,g,b) in colours if 32<r<86 and abs(g-r)<16 and abs(b-r)<22)>.75*sum(n for n,_ in colours)


def source_manifest(project):
    # Only authored inputs. The editor and exporter can rebuild their own caches.
    root=project.parent
    paths=[project, root/'Scenes/Atlas.judas', *(root/'Assets').rglob('*')]
    return {p.relative_to(root).as_posix():[p.stat().st_size,hashlib.sha256(p.read_bytes()).hexdigest()]
            for p in sorted(paths) if p.is_file()}


def author(build,out,project,api,size):
    prepare(project)
    env=dict(JUDAS_GRAPHICS=api,JUDAS_EDITOR_AUTOTEST=str(out/'edit'),JUDAS_EDITOR_AUTOTEST_COMMANDS='atlas')
    if size=='1920x1080':
        env['JUDAS_EDITOR_AUTOTEST_1080']='1'
    data=run(out,'edit',[build/'judas_editor',project],env)
    assert ('renderer=Vulkan' in data)==(api=='vulkan')
    assert 'FAIL' not in data and 'saved three settlements: PASS' in data and '[drawable] '+size in data,out
    assert data.count('away edits share untouched Harbour source: PASS')==3
    assert data.count('[Atlas source]')==10
    inspect_cross(out)
    landmarks(project)
    (out/'inputs.json').write_text(json.dumps(source_manifest(project),indent=2)+'\n')
    print('Authored three settlements',api,size,flush=True)


FRAMES=3320
SLOTS=(610,1196,2438)

def legs(resume=0):
    """Cold probes repeat the remaining controls after the snapshot tick."""
    offset=resume-2 if resume else 0
    lines=[f'FRAMES {FRAMES-offset}', 'FRAME_SECONDS 0.016666667']
    if resume:
        lines.extend([f'LOAD_SLOT test-atlas-{resume} 2','WAIT_SERVICES save 30000 2'])
    for t,end in [(50,685),(804,1510),(1630,2530),(2650,FRAMES-1)]:
        if end>resume:
            lines.append(f'AXIS move_y 1 {max(1,t-offset)} {end-offset}')
    for t,key,length in [(556,'pulse',1),(685,'highlands',1),(1510,'coast',1),(2396,'jump',100),
                         (2530,'harbour',1),(3180,'pulse',1)]:
        if t+length>resume:
            lines.append(f'ACTION {key} 1 {max(1,t-offset)} {t-offset+length}')
    return '\n'.join(lines)


def fresh_game(game,out,api,size):
    route=legs()+'\nPRESENT_ALL'
    for t in SLOTS:
        route+=f'\nSAVE_SLOT test-atlas-{t} {t}\nWAIT_SERVICES save 30000 {t}'
    for t,label in [(120,'arrival'),(360,'pond'),(605,'swim'),(700,'ferry'),(810,'lane'),(1310,'cross'),
                    (1640,'coast'),(2260,'ocean'),(2450,'shore'),(2555,'home'),(2730,'return')]:
        route+=f'\nSCREENSHOT {t} {out}/{label}.png'
    return player(game,out,api,size,'journey',route)


def journey(data,editor_play=False):
    assert 'ATLAS_BLOCK' not in data and 'Script error' not in data
    arrived=list(records(data,'ARRIVE').values())
    view=list(records(data,'ATLAS_VIEW').values())
    assert [v[1] for v in arrived]==[0,1,2,0] and all(v[4]>0 for v in arrived),arrived
    assert [v[1] for v in view]==[0,1,2,0] and all(v[3] and v[4]<=768 for v in view),view
    assert len({v[2] for v in arrived})==4 and len({tuple(v[3].values()) for v in arrived})==3
    assert arrived[0][3]==arrived[-1][3]
    rows=records(data,'ATLAS')
    assert len(rows)>=(92 if editor_play else 108),len(rows)
    for row in rows.values():
        t,site=row[:2]
        visit=3 if t>2530 else site
        assert row[15]==arrived[visit][2] and row[8]==arrived[visit][3],row
        assert row[13]>0 and row[14]==[109,106,107][site],row
        assert 0<row[16]<=768 and 6<=row[17]<=384 and row[18]>0,row
        # Pixel-quantised drags at 720p and 1080p author slightly different
        # footprints. Compare with the actual seeded field for this recipe.
        assert 220<row[19]<240 and row[19]==rows[30][19]
        assert abs(row[9]+row[10]-row[19])<1e-6,row
    def at(a,b,predicate):
        return any(a<=t<=b and predicate(r) for t,r in rows.items())
    road=lambda r:r[5] and r[7]==101 and abs(r[2])<.01
    wet=lambda r:not r[5] and r[6]>.75 and not r[12]
    assert at(60,150,lambda r:r[7]==3 and r[5] and not r[6])
    assert at(190,330,road) and at(530,679,wet)
    assert at(2760,2980,road)
    assert all(at(830,1510,lambda r:r[7]==owner and r[5]) for owner in (105,103,104))
    assert all(r[5] and not r[6] for t,r in rows.items() if 810<=t<=1500)
    assert at(1620,1700,lambda r:r[5] and not r[6]) and at(2410,2520,lambda r:r[6]>.6)
    # Preserve the exact sleeping ledger through two unrelated visits.
    away=[r for r in rows.values() if r[1]!=0]
    assert all(r[12] for r in away) and len({tuple(r[9:12]) for r in away})==1
    pulses=list(records(data,'ATLAS_PULSE').values())
    assert len(pulses)==(1 if editor_play else 2) and all(p[1] for p in pulses),pulses
    if not editor_play:
        assert at(2400,2520,lambda r:not r[5] and r[6]>.5)
        assert at(3130,3300,wet)
    return rows


def gameplay(game,out,api,size):
    data=fresh_game(game,out,api,size)
    rows=journey(data)
    revisions=re.findall(r'\[Atlas source\] \d+ ([a-f0-9]{64}) ',(game.parent/'edit.log').read_text())
    assert len(set(revisions))==10
    counts=[]
    for t in SLOTS:
        slot=next((out/'data').rglob(f'test-atlas-{t}.save')).read_bytes()
        assert all(h.encode() in slot for h in revisions)
        data=player(game,out,api,size,f'cold{t}',legs(t))
        restore=list(records(data,'ATLAS_RESTORE').values())
        snapshot=rows[t//30*30]
        assert restore==[[t+1,snapshot[1],snapshot[15],snapshot[8]]],restore
        resumed=records(data,'ATLAS')
        expected={i for i in rows if i>t}
        assert expected==set(resumed), (t,expected^set(resumed))
        # A non-presenting cold replay has no visual cache. Check every
        # physical and ledger field, excluding only render-only counters.
        for i in expected:
            assert rows[i][:16]==resumed[i][:16] and rows[i][19]==resumed[i][19],(t,i,rows[i],resumed[i])
        assert list(records(data,'ATLAS_PULSE').values())==[[3180,True]]
        counts.append(len(expected))
    # Use the project's actual F6/F7 bindings as well as dedicated harness slots.
    route=f"""FRAMES 760
FRAME_SECONDS 0.016666667
PRESENT_ALL
ACTION highlands 1 42 43
AXIS move_y 1 161 316
ACTION save 1 330 331
WAIT_SERVICES save 30000 360
ACTION coast 1 390 391
ACTION view 1 511 512
SCREENSHOT 540 {out}/southern-view.png
ACTION load 1 570 571
WAIT_SERVICES save 30000 608
SCREENSHOT 740 {out}/reload.png"""
    normal=player(game,out,api,size,'visit',route)
    stops=list(records(normal,'ARRIVE').values())
    assert [a[1] for a in stops]==[0,1,2]
    assert list(records(normal,'ATLAS_RESTORE').values())==[[332,1,stops[1][2],stops[1][3]]]
    # Restore rewinds the script clock. Later pre-load ticks belong to the coast.
    before,after=normal.split('JS: ATLAS_RESTORE ')
    before=records(before,'ATLAS')
    last=records(after,'ATLAS')
    assert before[max(before)][1]==2 and before[max(before)][14]==107
    assert len(last)>=5 and all(r[1]==1 and r[5] and r[14]==106 for r in last.values())
    assert [row[1] for row in records(normal,'ATLAS_SLOT').values()]==['completed']
    if (api,size)==CELLS[0]:
        # Put a directory in the would-be backup's place in a private test
        # profile. No disk fill or permissions changes. F6 must not report
        # success or replace the only good slot. F7 reads it back afterwards.
        refused=out/'obstructed'
        source=next((out/'data').rglob('atlas.save'))
        save=refused/source.relative_to(out)
        blocker=save.with_suffix('.previous')
        blocker.mkdir(parents=True)
        try:
            prior=source.read_bytes()
            save.write_bytes(prior)
            # A failed save terminates TestHarness immediately, before
            # the next UI callback. Require the precise refusal and then
            # exercise F7 from a new process, with the obstacle still there.
            try:
                player(game,refused,api,size,'blocked',"""FRAMES 160
PRESENT_ALL
FRAME_SECONDS 0.016666667
ACTION save 1 60 61
WAIT_SERVICES save 30000 100""")
            except subprocess.CalledProcessError as error:
                reason=(refused/'blocked.log').read_text()
                assert error.returncode==1 and '[TestHarness] refusing nonregular slot' in reason
                assert '"completed"' not in reason and save.read_bytes()==prior
            else:
                raise AssertionError('test save unexpectedly overwrote the existing slot')
            failed=player(game,refused,api,size,'retained',"""FRAMES 144
PRESENT_ALL
FRAME_SECONDS 0.016666667
ACTION load 1 50 51
WAIT_SERVICES save 30000 88""")
            assert save.read_bytes()==prior
            assert records(failed,'ATLAS_RESTORE')==records(normal,'ATLAS_RESTORE')
        finally:
            blocker.rmdir()
    print(api,size,'Atlas arrivals, journey, save/load and identical cold rows',counts,flush=True)


def measure(game,out,api,size):
    import itertools
    import shutil
    # Sample total device occupancy, including the compositor. These are
    # sampled high-water values, not GPU allocation counts for the game.
    sampler=None
    with (out/'gpu.csv').open('w') as gpu:
        if shutil.which('nvidia-smi'):
            sampler=subprocess.Popen(['nvidia-smi','--query-gpu=timestamp,name,driver_version,memory.used',
                                      '--format=csv,noheader,nounits','-lms','250'],stdout=gpu)
        try:
            data=timing(game,out,api,size,legs()+'\nPRESENT_ALL')
        finally:
            if sampler:
                sampler.terminate()
                sampler.wait(timeout=10)
    rows=journey(data)
    gpu=[int(m) for m in re.findall(r'GTX 970, [^,]*, (\d+)',(out/'gpu.csv').read_text())]
    frames=[dict(re.findall(r'(\w+)=([-.0-9]+)',line)) for line in data.splitlines() if '[HarnessPresent]' in line]
    assert len(frames)==FRAMES and all(int(r['steps'])==1 and float(r['discarded'])==0 and
        int(r['triangles'])>0 and r['capture']=='0' and r['interval']=='0' and r['capped']=='0' for r in frames)
    def window(a,b):
        t=[float(r['intervalMs']) for r in frames[a:b]]
        return dict(start=a,n=len(t),p50_p95_p99_max=[sorted(t)[math.ceil(len(t)*x)-1] for x in [.5,.95,.99,1.]],
                    misses=[sum(v>x for v in t) for x in [8.33,16.67]],
                    longest=[max((len(list(g)) for k,g in itertools.groupby(t,lambda v:v>x) if k),default=0)
                             for x in [8.33,16.67]],worst=a+t.index(max(t)))
    views=list(records(data,'ATLAS_VIEW').values())
    d=dict(firstFrameActiveMs=float(frames[0]['activeMs']),allIntervals=window(1,FRAMES),views=views,
           memorySampleCount=len(gpu),devicePeakMiB=max(gpu,default=None),
           sampledMaxResident=max(r[16] for r in rows.values()),sampledMaxGroundBodies=max(r[13] for r in rows.values()))
    for i,(name,lo,hi) in enumerate([('pond',1,685),('junction',685,1510),('sea',1510,2530),('return',2530,FRAMES)]):
        cut=views[i][0]+1
        d[name]=dict(prepare=window(lo,cut),explore=window(cut,hi))
    (out/'journey.json').write_text(json.dumps(d,indent=2)+'\n')
    print(api,size,'Atlas whole trip',d['allIntervals'],d['devicePeakMiB'],flush=True)


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('build',type=Path)
    p.add_argument('out',type=Path)
    p.add_argument('--cell',type=int,choices=range(4),default=0)
    p.add_argument('--part',choices=['author','focus','editor','export','player','timing'],default='author')
    args=p.parse_args()
    build,out=args.build.resolve(),args.out.resolve()
    for k in ('CONFIG','DATA','CACHE','STATE'):
        os.environ[f'XDG_{k}_HOME']=str(out/k.lower())
    api,size=CELLS[args.cell]
    project=out/'Review/Atlas.judasproj'
    cell=out/(api+size)
    cell.mkdir(exist_ok=True,parents=True)
    if args.part=='author':
        author(build,out,project,api,size)
    elif args.part=='focus':
        env=dict(JUDAS_GRAPHICS=api,JUDAS_EDITOR_AUTOTEST=str(cell/'focus'),JUDAS_EDITOR_AUTOTEST_COMMANDS='atlas-focus')
        if size=='1920x1080':
            env['JUDAS_EDITOR_AUTOTEST_1080']='1'
        # Inspect a first open. Reusing Play's workspace can legitimately
        # restore the Game tab and hide the Scene that we want to measure.
        with tempfile.TemporaryDirectory(dir=cell) as profile:
            for k in ('CONFIG','DATA','CACHE','STATE'):
                env[f'XDG_{k}_HOME']=str(Path(profile)/k.lower())
            data=run(cell,'focus',[build/'judas_editor',project],env)
        assert 'FAIL' not in data and '[drawable] '+size in data
        assert ('renderer=Vulkan' in data)==(api=='vulkan')
        assert 'opens above the full curved road: PASS' in data
        assert data.count('Frame selection uses local up without editing: PASS')==3
        assert data.count('a planet anchor has no free transform handles: PASS')==3
        for expected in ('inspect the full scene offsets without editing',
                         'visiting Highlands keeps the coast foundation coordinates',
                         'Update foundation publishes its width',
                         'Undo refreshes the open foundation controls',
                         'Redo refreshes the open foundation controls',
                         'foundation history preserves the browser destination and saved state',
                         'a beacon child keeps ordinary handles',
                         'mixed anchor selection cannot change either transform'):
            assert expected+': PASS' in data,expected
        from PIL import Image
        with Image.open(cell/'focus.entry.png') as shot:
            # Both ponds, the road and the green surface must be visible
            # inside Scene. A plausible camera pose alone is insufficient.
            w,h=shot.size
            crop=shot.convert('RGB').crop((w//3,h//3,2*w//3,5*h//6))
            colours=crop.getcolors(crop.width*crop.height)
            assert sum(n for n,(r,g,b) in colours if 32<r<86 and abs(g-r)<16 and abs(g-b)<22)>7000
            assert sum(n for n,(r,g,b) in colours if b>70 and b-r>40 and g-r>27 and b>g)>6000
            assert sum(n for n,(r,g,b) in colours if g-r>20 and g-b>14)>50000
        print('First view, framing, foundation history and mixed selection',api,size,flush=True)
    elif args.part=='editor':
        (cell/'run.0.atlas').touch()
        print(api,size,'Editor Play samples',len(journey(editor(build,cell,project,api,size),True)),flush=True)
    elif args.part=='export':
        run(out,'export',[build/'judas_export','--native',project,out/'full'])
        (out/'full').rename(out/'relocated')
    else:
        hidden=out/'hidden'
        project.parent.rename(hidden)
        try:
            if args.part=='player':
                gameplay(out/'relocated',cell,api,size)
            elif args.part=='timing':
                measure(out/'relocated',cell,api,size)
        finally:
            hidden.rename(project.parent)
    assert source_manifest(project)==json.loads((out/'inputs.json').read_text()), 'authored inputs changed'


if __name__=='__main__':
    main()
