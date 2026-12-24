"""Probe actual shared slots from an independent game script through rain, dry and cold restore."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

from PIL import Image
from desktop_material_wetness import prepare, ROOT


def fixture(out):
    project = prepare(out)
    scene = project.parent/'Scenes/main.judas'
    text = scene.read_text()
    for i, name in enumerate(('clay','stone','glaze')):
        text = text.replace(f'{61000+2*i:032d}', f'{61001+2*i:032d}')
        mat = project.parent/f'Assets/{name}-1.judasmat'
        mat.write_text(mat.read_text().replace('wetness 1 ', 'wetness 0 '))
    region = json.dumps(json.dumps(dict(version=1,seed=31,profile=dict(rain=1,cloudCoverage=0))))
    scene.write_text(text.replace('next-id 20','next-id 21')+f'''
object 20 "Test weather"
 position 0 0 0
 rotation 1 0 0 0
 scale 1 1 1
 weather.region {region}
end
''')
    script = project.parent/'Assets/player.js'
    original = (ROOT/'projects/browser_player_lab/Assets/player.js').read_text()
    script.write_text(original.replace('import {input,','import {entity,weather,input,').replace(
        'this.state.time+=dt;', '''this.state.time+=dt;
    this.state.count=(this.state.count||0)+1;
    const n=this.state.count;
    if(n===231)entity(20).weather.transition({rain:0},0);
    if(n%10===0){
      const row=[n,weather.sample(this.entity.transform.position).rain];
      for(const id of [14,15,16,17,18,19]){
        const m=entity(id).material(0).state;
        row.push([m.asset,m.baseColor.x,m.roughness,m.overridden]);
      }
      console.log("RAIN_PROBE "+JSON.stringify(row));
    }'''))
    return project, scene


def check(log, end):
    rows = {r[0]:r for r in (json.loads(line.split('RAIN_PROBE ')[1])
            for line in log.splitlines() if 'RAIN_PROBE [' in line)}
    assert 100 in rows and 220 in rows and end in rows, sorted(rows)
    for n in (100,220,400,end):
        row = rows[n]
        assert row[1] == (1 if n < 231 else 0), row
        for i,(dark,smooth) in enumerate(((.65,.2),(.35,.6),(.05,.8))):
            top, bottom = row[i+2], row[i+5]
            assert top[0]==bottom[0] and not top[3] and top[1:3]==rows[100][i+2][1:3], row
            amount = min(1,(n-1)/120) if n<231 else max(0,1-(n-231)/240)
            assert abs(bottom[1]-top[1]*(1-dark*amount))<.005, row
            assert abs(bottom[2]-top[2]*(1-smooth*amount))<.005, row
            assert bottom[3]==(amount>0), row
    return rows


def run(build, out, cover=None):
    out.mkdir()
    project, scene = fixture(out)
    env = {k:v for k,v in os.environ.items() if not k.startswith('JUDAS_')}
    env.update(SDL_AUDIODRIVER='dummy',XDG_CACHE_HOME=str(out/'cache'),XDG_DATA_HOME=str(out/'data'),
               XDG_CONFIG_HOME=str(out/'config'))

    def launch(name, cmd, **options):
        log = out/(name+'.log')
        diagnostics=out/(name+'.stderr')
        with log.open('w') as f, diagnostics.open('w') as err:
            subprocess.run(cmd,env=dict(env,**options),stdout=f,stderr=err,check=True,timeout=210)
        return log.read_text()+'\n'+diagnostics.read_text()

    def editor(name, marks, **opts):
        for mark in marks:
            (out/f'{name}.{mark}').touch()
        return launch(name,[build/'judas_editor',project],JUDAS_ENGINE_ROOT=str(ROOT),
                      JUDAS_EDITOR_AUTOTEST=str(out/name),JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1',**opts)

    assert 'rain response attachment and history: PASS' in editor('attach',['0.rain'])
    shutil.copyfile(out/'attach.0.saved.judas',scene)
    if cover:
        cover.configure(scene)
    verify = cover.check if cover else check
    for api in ('opengl','vulkan'):
        for h in (720,1080):
            name=f'editor-{api}-{h}'
            log=editor(name,['0.play','0.resident','0.drive','0.capture','1.quit'],
                       JUDAS_GRAPHICS=api,JUDAS_EDITOR_AUTOTEST_PLAY_SIZE='1',
                       **({'JUDAS_EDITOR_AUTOTEST_1080':'1'} if h==1080 else {}))
            assert 'finished 0' in log and 'diagnostics=0' in log and 'failed=0' in log
            assert ('Vulkan backend:' if api=='vulkan' else 'API=OpenGL') in log
            assert Image.open(out/f'{name}.0.png').size==(h*16//9,h)
            verify(log,450)
            print(name,flush=True)
            if os.getenv('RAIN_EDITOR_ONLY'): return
    launch('export',[build/'judas_export','--native',project,out/'game'],JUDAS_ENGINE_ROOT=str(ROOT))
    project.parent.rename(out/'source-away')
    (out/'game').rename(out/'relocated')
    for api in ('opengl','vulkan'):
        for h in (720,1080):
            name=f'{api}-{h}'
            w=h*16//9

            def game(tag, commands):
                route=out/f'{name}-{tag}.route'
                route.write_text(f'FRAMES 520\nFRAME_SECONDS 0.016666667\nEXPECT_VIEWPORT {w} {h} 30\n'+commands)
                log=launch(f'{name}-{tag}',[out/'relocated/judas'],JUDAS_GRAPHICS=api,
                           JUDAS_WINDOW_SIZE=f'{w}x{h}',JUDAS_TEST_SCRIPT=str(route))
                assert ('Vulkan backend:' if api=='vulkan' else 'API=OpenGL') in log
                return verify(log,500)

            save = name=='opengl-720'
            checkpoint = 160 if cover else 48
            control=game('control',(f'SAVE_SLOT test-rain {checkpoint}\nWAIT_SERVICES save 30000 {checkpoint}\n' if save else '')+
                         (f'SCREENSHOT 185 {out}/{name}-covered.png\n' if cover else '')+
                         f'SCREENSHOT 132 {out}/{name}-wet.png\nSCREENSHOT 505 {out}/{name}-dry.png\n')
            if save:
                restored=game('reload','LOAD_SLOT test-rain 2\nWAIT_SERVICES save 30000 2\n')
                samples = range(170 if cover else 60,501,10)
                assert min(restored)>=checkpoint-8 and all(control[n]==restored[n] for n in samples)
                print('fresh process restored',len(samples),'matching samples',flush=True)
            print(name,flush=True)


if __name__=='__main__':
    run(*(Path(arg).resolve() for arg in sys.argv[1:]))
