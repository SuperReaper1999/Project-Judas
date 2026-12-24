"""Drive Audio Listening Lab with only the supplied CC0 noise and impulse."""
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def fixture(out):
    root = out/'lab'
    shutil.copytree(ROOT/'projects/audio_lab',root,ignore=shutil.ignore_patterns('music.*','tone.*'))
    scene=root/'Scenes/listening.judas'
    text=scene.read_text()
    text=text[:text.index('object 20 ')]+text[text.index('object 22 '):]
    scene.write_text(text.replace('  audio.doorway -8 1.5 0\n','',1))
    script=root/'Assets/scripts/lab.js'
    s=script.read_text().replace("import {world,", "import {console,world,")
    s=s.replace("this.music=world.entity('20');this.tone=world.entity('21');","this.music=world.entity('24');")
    s=s.replace('this.tone.transform={position:{x:16*Math.sin(this.clock*2),y:2,z:-4}};', '')
    s=s.replace('const coordinate=this.hinge.state.coordinate;', '''this.tick=(this.tick||0)+1;
  const n=this.tick;
  if(n===479){console.log("DOOR_SIZE "+world.viewport.width+"x"+world.viewport.height);ui.quit();}
  if(n===40||n===235)this.action('door');
  if(n===205){this.pulse.playAudioOneShot();console.log("DOOR_PULSE "+audio.diagnostics.voices);}
  if(n>=340)this.entity.character.velocity={x:5,y:v.y,z:0};
  const coordinate=this.hinge.state.coordinate;
  if(n%5===0){
   const a=this.noise.audio,d=audio.diagnostics;
   console.log("DOOR_SAMPLE "+JSON.stringify([n,this.entity.transform.position.x,coordinate,
    a.occlusionGain,a.distanceGain,a.position,d.occlusionQueries,d.voices,d.streams,a.cutoff]));
  }''')
    script.write_text(s)
    return root/'audio_lab.judasproj',scene


def check(log):
    rows={r[0]:r for r in (json.loads(l.split('DOOR_SAMPLE ')[1]) for l in log.splitlines() if 'DOOR_SAMPLE [' in l)}
    for n in (35,150,200,230,335,455):
        print(rows.get(n),flush=True)
    assert len([l for l in log.splitlines() if 'DOOR_PULSE ' in l])==1
    assert 'DOOR_PULSE 4' in log and rows[200][7]==3 and rows[455][7]==3
    assert rows[230][5]>rows[150][5]>0
    assert rows[35][9]==1200 and rows[335][9]==1200
    assert rows[35][3]<.3 and rows[335][3]<.3
    for n in range(150,231,5):
        _,x,angle,gain,distance,cursor,queries,voices,streams,cutoff=rows[n]
        assert abs(x)<.01 and angle<-1.35 and gain>.99 and cutoff>23000
        assert abs(distance-4/(5+128**.5))<.001 and streams==1
    assert rows[455][1]>9 and rows[455][3]>.99
    assert abs(rows[455][4]-4/((rows[455][1]+8)**2+169)**.5)<.003


def launch(out,name, cmd, **opts):
    env={k:v for k,v in os.environ.items() if not k.startswith('JUDAS_')}
    env.update(SDL_AUDIODRIVER='dummy',XDG_DATA_HOME=str(out/'data'),
               XDG_CACHE_HOME=str(out/'cache'), XDG_CONFIG_HOME=str(out/'config'))

    log=out/(name+'.log')
    diagnostics=out/(name+'.stderr')
    with log.open('w') as f, diagnostics.open('w') as errors:
        subprocess.run(cmd,env=dict(env,**opts),stdout=f,stderr=errors,
                       check=True,timeout=180)
    return log.read_text()+'\n'+diagnostics.read_text()


def run(build,out):
    out.mkdir()
    project,scene=fixture(out)
    def editor(name,marks,**opts):
        for mark in marks:
            (out/f'{name}.{mark}').touch()
        return launch(out,name,[build/'judas_editor',project],JUDAS_ENGINE_ROOT=str(ROOT),
                      JUDAS_EDITOR_AUTOTEST=str(out/name),JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1',**opts)

    assert 'doorway link and history: PASS' in editor('author',['0.doorway'])
    saved=(out/'author.0.saved.judas').read_text()
    assert saved.count('audio.doorway -8 1.5 0')==2
    scene.write_text(saved)
    for api in ('opengl','vulkan'):
        for h in (720,1080):
            name=f'editor-{api}-{h}'
            log=editor(name,['0.capture','0.resident','0.play','0.drive','1.quit'],
                       JUDAS_GRAPHICS=api,JUDAS_EDITOR_AUTOTEST_PLAY_SIZE='1',
                       **({'JUDAS_EDITOR_AUTOTEST_1080':'1'} if h==1080 else {}))
            assert 'finished 0' in log and 'failed=0' in log and 'diagnostics=0' in log
            assert ('Vulkan backend:' if api=='vulkan' else 'API=OpenGL') in log
            check(log)
            print(name,flush=True)
    launch(out,'export',[build/'judas_export','--native',project,out/'game'],JUDAS_ENGINE_ROOT=str(ROOT))
    project.parent.rename(out/'source-away')
    (out/'game').rename(out/'relocated')
    players(out)


def players(out):
    for api in ('opengl','vulkan'):
        for h in (720,1080):
            name=f'player-{api}-{h}'
            # Run on wall time. A synthetic frame clock can outrun the audio device.
            # A decorated 1080p window can be shortened by the desktop panel.
            opts={'JUDAS_WINDOW_SIZE':f'{h*16//9}x{h}'}
            if h==1080:
                manifest=(out/'relocated/game.judasproj').read_text()
                identity=re.search(r'(?m)^save-identity "([a-f0-9]{64})"',manifest)[1]
                data=out/f'fullscreen-{api}'
                prefs=data/'Judas/settings'/identity/'preferences.json'
                prefs.parent.mkdir(parents=True)
                prefs.write_text(json.dumps(dict(version=1,game={},video=dict(
                    width=1920,height=1080,fullscreen=True))))
                opts={'XDG_DATA_HOME':str(data)}
            log=launch(out,name,[out/'relocated/judas'],JUDAS_GRAPHICS=api,**opts)
            assert f'DOOR_SIZE {h*16//9}x{h}' in log
            assert ('Vulkan backend:' if api=='vulkan' else 'API=OpenGL') in log
            check(log)
            print(name,flush=True)


if __name__=='__main__':
    run(*(Path(arg).resolve() for arg in sys.argv[1:]))
