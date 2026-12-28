"""ABI 6 script service. Use an empty output location and a Linux desktop."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

from palette import ROOT, SCENE


def main(build,out):
    out.mkdir()
    kit=build/'share/judas/editor-plugin/v1'
    if not (build/'SDK_MANIFEST.json').exists():
        sys.path.insert(0,str(ROOT/'tools'))
        import package_sdk
        kit=out/'share/judas/editor-plugin/v1'
        spec=json.loads((ROOT/'packaging/sdk-inventory.json').read_text())
        for name,source in package_sdk.editor_plugin_files(spec).items():
            dest=out/name
            dest.parent.mkdir(parents=True,exist_ok=True)
            shutil.copyfile(ROOT/source,dest)
    bundle=out/'lift'
    bundle.mkdir()
    for source,target in [(kit/'examples/Lift.c',bundle/'plugin.so'),
                          (Path(__file__).with_name('LiftControls.c'),out/'controls.so')]:
        subprocess.run(['cc','-Wall','-Werror','-std=c11','-shared','-fPIC','-I',kit/'include',source,'-o',target],check=True)
    (bundle/'plugin.json').write_text(json.dumps(dict(schema=1,id='lift',version=1)))
    panels=subprocess.check_output([sys.executable,'-B',kit/'bundle.py',bundle],text=True).strip()
    env={k:v for k,v in os.environ.items() if not k.startswith('JUDAS_')}
    env.update(SDL_AUDIODRIVER='dummy',SDL_VIDEODRIVER='x11',JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1')
    for key in ('CACHE','CONFIG','STATE','DATA'):
        env[f'XDG_{key}_HOME']=str(out/key)

    def run(label,command,**flags):
        path=out/(api+'-'+label+'.log')
        with path.open('wb') as log:
            p=subprocess.run(command,cwd=project.parent,env=dict(env,JUDAS_GRAPHICS=api,**flags),
                             stdout=log,stderr=subprocess.STDOUT,timeout=155)
        text=path.read_text(errors='replace')
        assert not p.returncode and 'FAIL' not in text,path
        return text

    def editor(mode,**flags):
        text=run(mode,[build/'judas_editor',project],JUDAS_EDITOR_AUTOTEST_PLUGIN=mode,
                 JUDAS_EDITOR_AUTOTEST=str(out/(api+'-'+mode)),**flags)
        assert ('renderer=Vulkan' in text)==(api=='vulkan')
        return text

    for api in ('opengl','vulkan'):
        for control in (True,False):
            root=out/(api+('-negative' if control else ''))
            assets=root/'Assets'
            assets.mkdir(parents=True)
            (root/'Scenes').mkdir()
            scene=root/'Scenes/main.judas'
            scene.write_text(SCENE)
            project=root/'Lift.judasproj'
            project.write_text('JudasProject 1\nname "Lift Fixture"\nstartup-scene "Scenes/main.judas"\n'
                               'export-asset-policy "closure"\nassets-dir "Assets"\nscenes-dir "Scenes"\nsaves-dir "Saves"\n')
            if control:
                old='export default class Old { start() {} }\n'
                meta='JudasAssetMeta 1\nid "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"\ntype script\nsource ""\n'
                (assets/'old.js').write_text(old)
                (assets/'old.js.judasmeta').write_text(meta)
                log=editor('lift-controls',JUDAS_EDITOR_PLUGIN=str(out/'controls.so'),LIFT_CONTROL_FIXTURE='1')
                assert 'stale apply rejected' in log and 'stale read rejected' in log
                assert 'rejected script checks keep history clean: PASS' in log
                assert (assets/'old.js').read_text()==old+'// newer\n'
                assert (assets/'old.js.judasmeta').read_text()==meta+'\n'
                assert len(list(assets.iterdir()))==2 and scene.read_text()==SCENE and not (root/'escape').exists()
                print(api,'refusals passed',flush=True)
                continue
            log=editor('lift',JUDAS_EDITOR_PLUGINS=panels)
            assert 'unload while compiling leaves no live proposal: PASS' in log
            assert 'binding redo and save: PASS' in log and 'Save source: PASS' in log
            script=assets/'Lift/behaviour.js'
            assert 'y:2' in script.read_text()
            key=re.search(r'id "([a-f0-9]{32})"',Path(str(script)+'.judasmeta').read_text())[1]
            assert key in scene.read_text()
            log=editor('lift-cold')
            assert 'Play executes revised source only: PASS' in log and 'Stop retains authored binding: PASS' in log
            print(api,key,'cold Play passed',flush=True)
            run('export',[build/'judas_export','--native',project,out/'cooked'])
            game=out/'relocated'
            (out/'cooked').rename(game)
            trace=out/'play.txt'
            trace.write_text('FRAMES 45\nFRAME_SECONDS 0.016666667\nENTITY 3\n')
            log=run('player',[game/'judas'],JUDAS_TEST_SCRIPT=str(trace))
            rows=[line.split(',') for line in log.splitlines() if line.partition(',')[0].isdigit()]
            assert len(rows)==45 and float(rows[-1][3])==2,rows[-1:]
            shutil.rmtree(game)
            print(api,'relocated height',rows[-1][3],flush=True)


if __name__=='__main__':
    main(*(Path(x).resolve() for x in sys.argv[1:]))
