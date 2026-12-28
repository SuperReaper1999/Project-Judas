"""Exercise the Outdoor public consumer, with disposable projects and fresh editor processes."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
HUD = 'bd7a9cddb5b85ee03930a88f173acc8b'


def fixture(path,planet):
    source=ROOT/'projects'/('terrain_v2_planet_workshop' if planet else 'terrain_v2_workshop')
    for folder in ('Scenes','Assets','Authoring'):
        if (source/folder).exists():
            shutil.copytree(source/folder,path/folder)
    project=path/'Outdoor.judasproj'
    project.write_text(re.sub(r'^name .*$', 'name "Outdoor Fixture"',
                              next(source.glob('*.judasproj')).read_text(),flags=re.M))
    if not planet:
        scene=path/'Scenes/highlands.judas'
        scene.write_text(re.sub(r'^ ui[.].*\n','',scene.read_text(),flags=re.M))
        script=path/'Assets/scripts/explorer.js'
        script.write_text(script.read_text().replace('game_ui','ui_'+HUD))
    return project


def main(build,out):
    out.mkdir()
    kit = build/'share/judas/editor-plugin/v1'
    if not (build/'SDK_MANIFEST.json').exists():
        sys.path.insert(0,str(ROOT/'tools'))
        import package_sdk
        kit = out/'share/judas/editor-plugin/v1'
        spec = json.loads((ROOT/'packaging/sdk-inventory.json').read_text())
        for name, source in package_sdk.editor_plugin_files(spec).items():
            dest = out/name
            dest.parent.mkdir(parents=True,exist_ok=True)
            shutil.copyfile(ROOT/source,dest)
    bundle = out/'outdoor'
    bundle.mkdir()
    source,target=kit/'examples/Outdoor.c',bundle/'plugin.so'
    subprocess.run(['cc','-Wall','-Werror','-std=c11','-shared','-fPIC','-I',kit/'include',source,'-o',target],check=True)
    (bundle/'plugin.json').write_text(json.dumps(dict(schema=1,id='outdoor',version=1)))
    panels = subprocess.check_output([sys.executable,'-B',kit/'bundle.py',bundle],text=True).strip()
    env = {k:v for k,v in os.environ.items() if not k.startswith('JUDAS_')}
    env.update(SDL_AUDIODRIVER='dummy',SDL_VIDEODRIVER='x11',JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1')
    for key in ('CACHE','CONFIG','STATE','DATA'):
        env[f'XDG_{key}_HOME']=str(out/key)

    def run(label,command,**flags):
        path = out/(api+'-'+label+'.log')
        with path.open('wb') as log:
            p = subprocess.run(command,cwd=project.parent,env=dict(env,JUDAS_GRAPHICS=api,**flags),
                               stdout=log,stderr=subprocess.STDOUT,timeout=150)
        text = path.read_text(errors='replace')
        assert not p.returncode and 'FAIL' not in text,path
        return text

    def editor(mode,**flags):
        text = run(mode,[build/'judas_editor',project],JUDAS_EDITOR_AUTOTEST_PLUGIN=mode,
                   JUDAS_EDITOR_AUTOTEST=str(out/(api+'-'+mode)),**flags)
        assert ('renderer=Vulkan' in text)==(api=='vulkan')
        return text

    for api in ('opengl','vulkan'):
        project=fixture(out/(api+'-globe'),True)
        assert 'outdoor saved: PASS' in editor('outdoor-planet',JUDAS_EDITOR_PLUGINS=panels)
        project=fixture(out/api,False)
        text=editor('outdoor',JUDAS_EDITOR_PLUGINS=panels)
        assert 'outdoor saved: PASS' in text and text.count('one Redo restores outdoor edit: PASS')==5,text[-500:]
        assert 'outdoor Stop clean: PASS' in editor('outdoor-cold')
        print(api,'planet and outdoor Undo/Redo, cold Play passed',flush=True)
        run('export',[build/'judas_export','--native',project,out/'cooked'])
        game=out/'relocated'
        (out/'cooked').rename(game)
        trace=out/'play.txt'
        trace.write_text('FRAMES 90\nFRAME_SECONDS 0.016666667\nENTITY 64\nAXIS move_x 1 10 75\n')
        log=run('player',[game/'judas'],JUDAS_TEST_SCRIPT=str(trace))
        last=next(line.split(',') for line in log.splitlines() if line.startswith('89,'))
        assert float(last[2])>3 and int(last[8])==1,last
        print(api,'supported Explorer position',last[2:5],flush=True)
        shutil.rmtree(game)
        print(api,'relocated player passed',flush=True)


if __name__=='__main__':
    main(*(Path(x).resolve() for x in sys.argv[1:]))
