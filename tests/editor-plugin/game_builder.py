"""Black-box Game Builder proof. Copy just this driver out of the checkout.
Run build with the SDK, cold with the bundle hidden, then play with only the export.
"""
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys


def run(label, cmd, **flags):
    env = {k:v for k,v in os.environ.items() if not k.startswith('JUDAS_')}
    log = work/(label+'.log')
    with log.open('wb') as output:
        p = subprocess.run(cmd,cwd=work,env=dict(env,SDL_AUDIODRIVER='dummy',
                           SDL_VIDEODRIVER='x11',**flags),stdout=output,stderr=subprocess.STDOUT,timeout=180)
    text = log.read_text(errors='replace')
    assert p.returncode==0 and ': FAIL' not in text,(log,text[-900:])
    return text


def editor(api,mode,**flags):
    label=api+'-'+mode
    text=run(label,[sdk/'judas_editor',project],JUDAS_GRAPHICS=api,
             JUDAS_EDITOR_AUTOTEST_PLUGIN=mode,JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1',
             JUDAS_EDITOR_AUTOTEST=str(work/label),**flags)
    assert ('renderer=Vulkan' in text)==(api=='vulkan')
    return text


def sources():
    return {str(p.relative_to(project.parent)):hashlib.sha256(p.read_bytes()).hexdigest()
            for p in [project,*project.parent.glob('Scenes/*'),*project.parent.rglob('Assets/**/*')] if p.is_file()}


def build():
    kit=sdk/'share/judas/editor-plugin/v1'
    run('starter',[sys.executable,'-B',kit/'examples/beacon_starter.py',sdk,project.parent])
    assert not list(project.parent.rglob('*.js'))
    assert not json.loads(scene.read_text())['data']['objects']
    before=sources()
    bundle=work/'builder'
    bundle.mkdir()
    run('compile',['cc','-std=c11','-Wall','-Werror','-shared','-fPIC','-I',kit/'include',
                   kit/'examples/GameBuilder.c','-o',bundle/'plugin.so'])
    (bundle/'plugin.json').write_text(json.dumps(dict(schema=1,id='builder',version=1)))
    panels=subprocess.check_output([sys.executable,'-B',kit/'bundle.py',bundle],text=True).strip()
    # Measure first-open sizing before the harness docks the panel. An earlier
    # run may have saved the narrow hierarchy dock in the desktop profile.
    assert 'builder game saved: PASS' in editor('opengl','builder',JUDAS_EDITOR_PLUGINS=panels,
                                              XDG_DATA_HOME=str(work/'builder-data'))
    run('validate',[sdk/'judas_scene_author','--validate','scene',scene])
    after=sources()
    assert {k for k in before if before[k]!=after[k]}=={'Scenes/main.judas'}
    assert set(after)-set(before)=={'Assets/Beacon/behaviour.js','Assets/Beacon/behaviour.js.judasmeta'}
    (work/'authoring.json').write_text(json.dumps(dict(before=before,after=after),indent=2))
    print('Blank starter to editable Beacon Run passed',flush=True)


def cold():
    assert not (work/'builder/plugin.so').exists()
    expected=json.loads((work/'authoring.json').read_text())['after']
    for api in ('opengl','vulkan'):
        text=editor(api,'builder-cold')
        assert 'game unchanged after Stop: PASS' in text and 'BEACON ready' in text,text[-650:]
        assert 'beacon transform restored: PASS' in text
        assert sources()==expected
        print(api,'plugin-free cold Play passed',flush=True)
    receipt=run('export',[sdk/'judas_export','--native',project,work/'export'])
    assert 'warning [restore]' not in receipt,receipt
    assert sources()==expected
    (work/'export').rename(work/'game')
    assert not list((work/'game').rglob('plugin.so'))


def play():
    assert not (work/'builder/plugin.so').exists() and not project.exists() and not (sdk/'judas_editor').exists()
    for api in ('opengl','vulkan'):
        for size in ('1280x720','1920x1080'):
            label=api+'-'+size
            route=work/(label+'.txt')
            route.write_text(f"""FRAMES 315
FRAME_SECONDS 0.016666667
ENTITY 1
SCREENSHOT 4 {work}/{label}-start.png
AXIS move_x 1 10 72
SCREENSHOT 74 {work}/{label}-lost.png
ACTION reset 1 80 82
AXIS move_y 1 90 110
AXIS move_x 1 116 216
AXIS move_y -1 225 245
SCREENSHOT 255 {work}/{label}-win.png
ACTION reset 1 270 272
""")
            text=run(label,[work/'game/judas'],JUDAS_GRAPHICS=api,JUDAS_WINDOW_SIZE=size,JUDAS_TEST_SCRIPT=str(route))
            assert ('Vulkan' in next(x for x in text.splitlines() if x.startswith('Graphics:')))==(api=='vulkan')
            events=re.findall(r'BEACON (\w+)',text)
            assert events==['ready','lost','ready','armed','delivered','ready'],(label,events)
            poses={int(s[0]):(float(s[2]),float(s[3])) for line in text.splitlines()
                   if (s:=line.split(','))[0].isdigit() and len(s)>=19}
            # From -Z, screen right is decreasing world X.
            assert poses[74][0]>0 and poses[255][0]<-4 and poses[314]==(5,0),poses.get(255)
            print(label,events,poses[255],flush=True)


if __name__=='__main__':
    mode=sys.argv[1]
    sdk,work=(Path(v).resolve() for v in sys.argv[2:])
    project=work/'Beacon/Beacon.judasproj'
    scene=project.parent/'Scenes/main.judas'
    {'build':build,'cold':cold,'play':play}[mode]()
