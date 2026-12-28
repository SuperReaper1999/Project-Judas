"""Run the P1 room, then equip it using the external component kit."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

import author


def main(build, out):
    out.mkdir()
    base = out/'base'
    author.main(build, base)
    exercise(build, out, base)


def exercise(build, out, base):
    kit = (build if (build/'SDK_MANIFEST.json').exists() else base)/'share/judas/editor-plugin/v1'
    bundle = out/'physics'
    bundle.mkdir()
    for source, dest in [(kit/'examples/PhysicsRoom.c', bundle/'plugin.so'),
                         (Path(__file__).with_name('ComponentControls.c'), out/'controls.so')]:
        subprocess.run(['cc','-std=c11','-Wall','-Werror','-shared','-fPIC','-I',kit/'include',
                        source,'-o',dest],check=True)
    (bundle/'plugin.json').write_text(json.dumps(dict(schema=1,id='physics',version=1)))
    panels = subprocess.check_output([sys.executable,'-B',kit/'bundle.py',bundle],text=True).strip()
    root = out/'project'
    root.mkdir()
    project = root/'Blockout.judasproj'
    shutil.copyfile(base/project.name,project)
    (root/'Scenes').mkdir()
    scene = root/'Scenes/main.judas'
    original = (base/'opengl-room.saved.judas').read_text().replace('object 1 "Origin"',
        'object 1 "Gravity"\n  gravity uniform 9.81\n  gravity.region box 60 60 60')
    scene.write_text(original)
    assets = root/'Assets'
    assets.mkdir()
    for name in ['audio_lab/Assets/audio/pulse.wav','renderer_v2_lab/Assets/materials/finish_32.judasmat',
                 'renderer_v2_lab/Assets/textures/checker.png','renderer_v2_lab/Assets/textures/normal.png']:
        for ext in ('','.judasmeta'):
            shutil.copy(author.root/'projects'/(name+ext),assets)
    broken = assets/'missing-map.judasmat'
    broken.write_text((assets/'finish_32.judasmat').read_text().replace('90f012428aa76e581fea5669b52d3c83','d'*32))
    (assets/'missing-map.judasmat.judasmeta').write_text('JudasAssetMeta 1\nid "cccccccccccccccccccccccccccccccc"\ntype material\nsource ""\n')
    (assets/'walk.js').write_text("""export default class {
 constructor({entity}) {this.entity=entity;}
 fixedUpdate(dt) {const motor=this.entity.character;let v=motor.velocity;v.x=1;motor.velocity=v;}
}
""")
    (assets/'walk.js.judasmeta').write_text('JudasAssetMeta 1\nid "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"\ntype script\nsource ""\n')
    env = {k:v for k,v in os.environ.items() if not k.startswith('JUDAS_')}
    env.update(SDL_AUDIODRIVER='dummy',SDL_VIDEODRIVER='x11')
    for k in ('CACHE','CONFIG','STATE','DATA'):
        env[f'XDG_{k}_HOME'] = str(out/k)

    def run(name, cmd, **settings):
        log = out/(name+'.log')
        with log.open('wb') as f:
            p = subprocess.run(cmd,cwd=out,env=dict(env,**settings),stdout=f,stderr=subprocess.STDOUT,timeout=150)
        text = log.read_text(errors='replace')
        assert not p.returncode and 'FAIL' not in text, log
        return text

    for api in ('opengl','vulkan'):
        for mode in ('physics','component-controls'):
            name = api+'-'+mode
            flags = dict(JUDAS_EDITOR_PLUGINS=panels) if mode=='physics' else dict(JUDAS_EDITOR_PLUGIN=str(out/'controls.so'))
            text = run(name,[build/'judas_editor',project],JUDAS_EDITOR_AUTOTEST_PLUGIN=mode,
                       JUDAS_EDITOR_AUTOTEST=str(out/name), JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1',
                       JUDAS_GRAPHICS=api,**flags)
            assert ('renderer=Vulkan' in text)==(api=='vulkan') and scene.read_text()==original
            if mode=='physics':
                assert 'component redo and reopen: PASS' in text
            else:
                assert 'rejected all component batches' in text and 'component controls clean: PASS' in text
            print(name,'PASS',flush=True)
    saved = (out/'opengl-physics.saved.judas').read_bytes()
    assert saved == (out/'vulkan-physics.saved.judas').read_bytes()
    scene.write_bytes(saved)
    # The exporter validates even unused assets. Retire our deliberately broken control.
    broken.unlink()
    (assets/"missing-map.judasmat.judasmeta").unlink()
    run('export',[build/'judas_export','--native',project,out/'cooked'])
    game = out/'relocated'
    (out/'cooked').rename(game)
    assert b'judas_editor_plugin' not in (game/'judas').read_bytes()
    for api in ('opengl','vulkan'):
        for entity in (8,11):
            label = api+str(entity)
            trace = out/(label+'.txt')
            trace.write_text(f'FRAMES 90\nFRAME_SECONDS 0.016666667\nENTITY {entity}\n')
            log = run(label,[game/'judas'],JUDAS_TEST_SCRIPT=str(trace),JUDAS_GRAPHICS=api)
            rows = [line.split(',') for line in log.splitlines() if line.partition(',')[0].isdigit()]
            assert len(rows)==90
            if entity==8:
                assert float(rows[0][3])>1 and abs(float(rows[-1][3])-.25)<.04
            else:
                assert float(rows[-1][2])-float(rows[0][2])>1 and abs(float(rows[-1][3])-.9)<.05
            print(label,rows[0][:4],rows[-1][:4],flush=True)
    shutil.rmtree(game)


if __name__=='__main__':
    main(*(Path(x).resolve() for x in sys.argv[1:]))
