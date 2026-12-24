"""Top row dry, bottom wet. Switch only the lower instances back to dry in game."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

from PIL import Image, ImageChops, ImageStat

ROOT = Path(__file__).resolve().parents[1]


def prepare(out):
    root = out/'controls'
    shutil.copytree(ROOT/'projects/browser_player_lab', root)
    scene = root/'Scenes/main.judas'
    text = scene.read_text().replace('  fidelity-policy none', '  linear-rendering true\n  exposure 1\n  fidelity-policy none')
    text = text[:text.index('object 3 "')] + text[text.index('object 13 "'):]
    text = text.replace('next-id 14', 'next-id 20')
    switches = []
    for i, (name, colour, rough, dark, smooth) in enumerate((
            ('clay', '.72 .23 .1', .88, .65, .2),
            ('stone', '.38 .43 .46', .76, .35, .6),
            ('glaze', '.06 .26 .43', .56, .05, .8))):
        for wet in (0, 1):
            key = f'{61000+i*2+wet:032d}'
            mat = root/'Assets'/f'{name}-{wet}.judasmat'
            mat.write_text(f'JudasMaterial 1\nmodel 1\nbase {colour} 1\nroughness {rough}\n' +
                           (f'wetness 1 {dark} {smooth}\n' if wet else ''))
            Path(str(mat)+'.judasmeta').write_text(f'JudasAssetMeta 1\nid "{key}"\ntype material\nsource ""\n')
            slot = json.dumps(f'1 "{key}" 0')
            text += f'''
object {14+i+wet*3} "{name}-{wet}"
 position {(i-1)*2.1} {2.48-wet*1.78} 0
 rotation 1 0 0 0
 scale 1 1 1
 render sphere
 render.radius .79
 render.color 1 1 1
 render.materials {slot}
 render.half-extents .79 .79 .79
 render.alpha 1
 render.secondary-color 1 1 1
 render.secondary-alpha 1
 render.mesh-asset ""
 render.texture-asset ""
end
'''
        switches.append(f'entity({17+i}).material(0).assign("{61000+i*2:032d}");')
    scene.write_text(text)
    script = root/'Assets/player.js'
    script.write_text(script.read_text().replace('import {input,', 'import {entity,input,').replace(
        'this.state.time+=dt;', 'this.state.time+=dt;if(input.axis("roll")>0 && !this.dried){' +
        ''.join(switches) + 'this.dried=true;console.log("DRY_INSTANCES");}'))
    return root/'Browser_Player_Lab.judasproj'


def run(build, out):
    out.mkdir()
    project = prepare(out)
    env = {k:v for k,v in os.environ.items() if not k.startswith('JUDAS_')}
    env.update(JUDAS_ENGINE_ROOT=str(ROOT), SDL_AUDIODRIVER='dummy', XDG_DATA_HOME=str(out/'data'),
               XDG_CACHE_HOME=str(out/'cache'), XDG_CONFIG_HOME=str(out/'config'))

    def launch(name, cmd, **options):
        log = out/(name+'.log')
        with log.open('w') as f:
            subprocess.run(cmd, env=dict(env, **options), stdout=f, stderr=subprocess.STDOUT,
                           check=True, timeout=180)
        return log.read_text()

    for api in ('opengl','vulkan'):
        for h in (720,1080):
            name = f'editor-{api}-{h}'
            for mark in ('0.capture','0.resident','0.play','1.quit'):
                (out/f'{name}.{mark}').touch()
            log = launch(name, [build/'judas_editor',project], JUDAS_GRAPHICS=api,
                         JUDAS_EDITOR_AUTOTEST=str(out/name), JUDAS_EDITOR_AUTOTEST_PLAY_SIZE='1',
                         JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1',
                         **({'JUDAS_EDITOR_AUTOTEST_1080':'1'} if h==1080 else {}))
            assert 'finished 0' in log and 'failed=0' in log and 'diagnostics=0' in log
            assert ('Vulkan backend:' if api=='vulkan' else 'API=OpenGL') in log
            assert Image.open(out/f'{name}.0.png').size == (h*16//9,h)
            print(name, flush=True)
    launch('export',[build/'judas_export','--native',project,out/'game'])
    project.parent.rename(out/'source-away')
    (out/'game').rename(out/'relocated')
    for api in ('opengl','vulkan'):
        for h in (720,1080):
            w = h*16//9
            name = f'{api}-{h}'
            route = out/(name+'.route')
            route.write_text(f'FRAMES 105\nFRAME_SECONDS 0.016666667\nEXPECT_VIEWPORT {w} {h} 30\n'
                             f'SCREENSHOT 40 {out}/{name}-wet.png\nAXIS roll 1 50 55\n'
                             f'SCREENSHOT 95 {out}/{name}-dry.png\n')
            log = launch(name,[out/'relocated/judas'],JUDAS_GRAPHICS=api,JUDAS_TEST_SCRIPT=str(route),
                         JUDAS_WINDOW_SIZE=f'{w}x{h}')
            assert 'DRY_INSTANCES' in log and ('Vulkan backend:' if api=='vulkan' else 'API=OpenGL') in log
            wet, dry = [Image.open(out/f'{name}-{state}.png').convert('RGB') for state in ('wet','dry')]
            diff = ImageChops.difference(wet,dry)
            changes = []
            for x in (.33,.5,.67):
                for y in (.37,.63):
                    box = (int(w*x-h*.09), int(h*(y-.09)), int(w*x+h*.09), int(h*(y+.09)))
                    changes.append(round(sum(ImageStat.Stat(diff.crop(box)).mean)/3,3))
            print(name, changes, flush=True)
            assert max(changes[::2]) < .1 and min(changes[1::2]) > .5, changes


if __name__ == '__main__':
    run(*(Path(arg).resolve() for arg in sys.argv[1:]))
