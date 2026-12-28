"""Exercise the packaged ABI 6 surface and actual editor. Supply a fresh output directory."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

root = Path(__file__).resolve().parents[2]


def main(build, out):
    out.mkdir()
    kit = build/'share/judas/editor-plugin/v1'
    if not (build/'SDK_MANIFEST.json').exists():
        sys.path.insert(0, str(root/'tools'))
        import package_sdk
        kit = out/'share/judas/editor-plugin/v1'
        spec = json.loads((root/'packaging/sdk-inventory.json').read_text())
        for name, source in package_sdk.editor_plugin_files(spec).items():
            dest = out/name
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(root/source, dest)
    for source in [kit/'examples/Room.c', root/'tests/editor-plugin/AuthorControls.c']:
        shutil.copyfile(source, out/source.name)
        subprocess.run(['cc', '-std=c11', '-Werror', '-Wall', '-shared', '-fPIC', '-I', kit/'include',
                        source.name, '-o', source.stem+'.so'], cwd=out, check=True)

    bundle = out/'room'
    bundle.mkdir()
    (out/'Room.so').rename(bundle/'plugin.so')
    (bundle/'plugin.json').write_text(json.dumps(dict(schema=1,id='room',version=1)))
    panels = subprocess.check_output([sys.executable,'-B',kit/'bundle.py',bundle],text=True).strip()
    project = out/'Blockout.judasproj'
    project.write_text('JudasProject 1\nname "Blockout"\nstartup-scene "Scenes/main.judas"\n'
                       'assets-dir "Assets"\nscenes-dir "Scenes"\nsaves-dir "Saves"\n')
    (out/'Assets').mkdir()
    (out/'Scenes').mkdir()
    scene = out/'Scenes/main.judas'
    author = build/'judas_scene_author'
    blank = out/'blank.judas'
    subprocess.run([author,'--create','scene',blank],cwd=out,check=True)
    subprocess.run([author,'--add-object','scene',blank,scene,'1','Origin'],cwd=out,check=True)
    subprocess.run([author,'--validate','scene',scene],cwd=out,check=True)
    original = scene.read_bytes()
    env = {k:v for k,v in os.environ.items() if not k.startswith('JUDAS_')}
    env.update(SDL_AUDIODRIVER='dummy', SDL_VIDEODRIVER='x11', JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1')
    for k in ('CACHE','CONFIG','STATE','DATA'):
        env[f'XDG_{k}_HOME'] = str(out/k)
    for api in ('opengl','vulkan'):
        for mode in ('room','author-controls','author-play'):
            label = out/(api+'-'+mode)
            settings = dict(env, JUDAS_GRAPHICS=api, JUDAS_EDITOR_AUTOTEST=str(label),
                            JUDAS_EDITOR_AUTOTEST_PLUGIN=mode)
            if mode=='room':
                settings['JUDAS_EDITOR_PLUGINS'] = panels
            else:
                settings['JUDAS_EDITOR_PLUGIN'] = str(out/'AuthorControls.so')
            if mode=='author-play':
                settings['AUTHOR_PLAY_CONTROL']='1'
            log = label.with_suffix('.log')
            with log.open('wb') as f:
                p = subprocess.run([build/'judas_editor',project],cwd=out,env=settings,
                                   stdout=f,stderr=subprocess.STDOUT,timeout=120)
            text = log.read_text(errors='replace')
            assert not p.returncode and 'FAIL' not in text and original == scene.read_bytes(), log
            assert ('renderer=Vulkan' in text) == (api=='vulkan'), log
            if mode=='room':
                for witness in ('read-only room preview','selection change retires preview','selected floor',
                                'frame reveals scene','one undo restores stool','redo restores stool',
                                'one undo restores room baseline','redo restores room','room reopened without plugin'):
                    assert witness+': PASS' in text, log
                subprocess.run([build/'judas_scene_author','--validate','scene',label.with_suffix('.saved.judas')],
                               cwd=out,check=True)
                cold = dict(env,JUDAS_GRAPHICS=api,JUDAS_EDITOR_AUTOTEST=str(out/(api+'-cold')),
                            JUDAS_EDITOR_AUTOTEST_PLUGIN='room-cold')
                log = out/(api+'-cold.log')
                with log.open('wb') as f:
                    subprocess.run([build/'judas_editor',label.with_suffix('.saved.judas')],cwd=out,env=cold,
                                   stdout=f,stderr=subprocess.STDOUT,check=True,timeout=90)
                assert 'cold room without plugin: PASS' in log.read_text(), log
            elif mode=='author-controls':
                assert text.count('rejection ') == 11 and 'mixed batch and replay refusal passed' in text, log
                assert 'control history and next ID: PASS' in text, log
            else:
                assert 'refused in Play 3' in text and 'Play refuses authored changes: PASS' in text, log
            print(api,mode,'PASS',flush=True)
    assert (out/'opengl-room.saved.judas').read_bytes() == (out/'vulkan-room.saved.judas').read_bytes()


if __name__ == '__main__':
    main(*(Path(x).resolve() for x in sys.argv[1:]))
