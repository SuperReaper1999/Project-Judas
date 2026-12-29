"""Author a panel in an editor document, reopen in Play and relocate a native export."""
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys

from PIL import Image, ImageStat
from desktop_room_probe import game_rect
from desktop_material_wetness import ROOT, prepare


def fixture(out):
    project = prepare(out)
    assets = project.parent / 'Assets'
    shutil.copyfile(ROOT / 'projects/browser_player_lab/Assets/player.js', assets / 'player.js')
    (assets / 'clay-0.judasmat').write_text(
        'JudasMaterial 1\nmodel 1\nbase 1 1 1 1\nmetallic 0\nroughness 1\n')
    scene = project.parent / 'Scenes/main.judas'
    text = scene.read_text().split('object 14 "')[0]
    text = text.replace('  ambient 0.16 0.17 0.19', '  ambient 0 0 0\n  sun-enabled false')
    assert 'sun-enabled false' in text
    scene.write_text(text + r'''
object 14 "White PBR wall"
 position 0 1.6 -0.1
 rotation 1 0 0 0
 scale 1 1 1
 render box
 render.half-extents 6 2.8 .1
 render.radius .5
 render.color 1 1 1
 render.materials "1 \"00000000000000000000000000061000\" 0"
 render.alpha 1
 render.secondary-color 1 1 1
 render.secondary-alpha 1
 render.mesh-asset ""
 render.texture-asset ""
end
''')
    return project, scene


def samples(image, viewport_height):
    def sample(x, y):
        a, b = round(image.width*x), round(image.height*y)
        return tuple(round(v) for v in ImageStat.Stat(image.crop((a-2,b-2,a+3,b+3))).mean)
    # HUD corners locate the centre. The Play camera projects over the full
    # docked viewport, including the margins outside the 16:9 HUD canvas.
    offset = viewport_height * .10 * 16/9
    return (sample(.5, .5), sample(.5 + offset/image.width, .5),
            sample(.5, .5 - offset/image.height))


def read_samples(name, path, h, editor):
    with Image.open(path) as frame:
        image = frame.convert('RGB')
    assert image.size == (h*16//9, h), image.size
    viewport_height = h
    if editor:
        image = image.crop(game_rect(image))
        log = (path.parent / (name + '.log')).read_text()
        probe = re.findall(r'PLAYER_PROBE (\{.*\})', log)
        viewport = json.loads(probe[-1])['viewport']
        assert abs(viewport['width'] - image.width) <= 4
        viewport_height = viewport['height']
        print(name, 'Play viewport', viewport, flush=True)
    centre, side, top = samples(image, viewport_height)
    print(name, 'centre/side/top RGB', centre, side, top, flush=True)
    return centre, side, top


def verify(name, path, h, editor, enabled):
    centre, side, top = read_samples(name, path, h, editor)
    if enabled:
        assert centre[0] > 105 and centre[0] > centre[1]+20 > centre[2]+35
        assert centre[0] > side[0] > top[0]+8
    else:
        assert max(centre + side + top) < 5
    return centre, side, top


def variants(build, out):
    # Exercise ordinary scene-file changes through Play using a separate copy.
    # The exported project stays relocated and untouched.
    folder = out/'variants'
    folder.mkdir()
    project, scene = fixture(folder)
    original = (out/'author.0.saved.judas').read_text()
    env = {k:v for k,v in os.environ.items() if not k.startswith('JUDAS_')}
    env.update(SDL_AUDIODRIVER='dummy', XDG_DATA_HOME=str(out/'data'),
               XDG_CACHE_HOME=str(out/'cache'), XDG_CONFIG_HOME=str(out/'config'),
               JUDAS_ENGINE_ROOT=str(ROOT), JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1',
               JUDAS_EDITOR_AUTOTEST_PLAY_SIZE='1')
    for mode, old, new in [('rotate', 'rect-width-axis 1 0 0', 'rect-width-axis 0 1 0'),
                           ('reverse', 'rect-direction 0 0 -1', 'rect-direction 0 0 1'),
                           ('small', 'rect-width 3', 'rect-width 0.6')]:
        assert original.count(old) == 1
        scene.write_text(original.replace(old, new))
        for api in ('opengl', 'vulkan'):
            name = f'{mode}-{api}-720'
            for mark in ('0.capture', '0.resident', '0.play', '1.quit'):
                (folder / f'{name}.{mark}').touch()
            log = folder / (name + '.log')
            with log.open('w') as f:
                subprocess.run([build/'judas_editor', project], cwd=folder, check=True, timeout=300,
                               env=dict(env, JUDAS_GRAPHICS=api, JUDAS_EDITOR_AUTOTEST=str(folder/name)),
                               stdout=f, stderr=subprocess.STDOUT)
            result = log.read_text()
            assert ('Vulkan backend:' if api == 'vulkan' else 'API=OpenGL') in result
            assert 'finished 0' in result and 'failed=0' in result and 'diagnostics=0' in result
            centre, side, top = read_samples(name, folder/f'{name}.0.png', 720, True)
            if mode == 'rotate':
                assert centre[0] > top[0] > side[0]+8
            elif mode == 'reverse':
                assert max(centre + side + top) < 5
            else:
                assert 30 < centre[0] < 110 and abs(side[0]-top[0]) < 8
    print('PASS authored roll, facing and size controls', flush=True)


def run(build, out):
    out.mkdir()
    project, scene = fixture(out)
    env = {k:v for k,v in os.environ.items() if not k.startswith('JUDAS_')}
    env.update(SDL_AUDIODRIVER='dummy', XDG_DATA_HOME=str(out/'data'),
               XDG_CACHE_HOME=str(out/'cache'), XDG_CONFIG_HOME=str(out/'config'))

    def launch(name, cmd, **options):
        log = out / (name + '.log')
        with log.open('w') as f:
            subprocess.run(cmd, env=dict(env, **options), stdout=f, stderr=subprocess.STDOUT,
                           cwd=out, check=True, timeout=300)
        result = log.read_text()
        api = options.get('JUDAS_GRAPHICS')
        if api:
            assert ('Vulkan backend:' if api == 'vulkan' else 'API=OpenGL') in result
        return result

    def editor(name, marks, **options):
        for mark in marks:
            (out / f'{name}.{mark}').touch()
        return launch(name, [build/'judas_editor', project], JUDAS_ENGINE_ROOT=str(ROOT),
                      JUDAS_EDITOR_AUTOTEST=str(out/name), JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1',
                      **options)

    assert 'rectangular light history, rejection and reopen: PASS' in editor('author', ['0.rectangle'])
    saved = out / 'author.0.saved.judas'
    assert 'rect-width' in saved.read_text()
    cases = [(api, h) for api in ('opengl', 'vulkan') for h in (720, 1080)]
    expected = {}
    for enabled in (False, True):
        if enabled:
            shutil.copyfile(saved, scene)
        for api, h in cases:
            name = f'{"lit" if enabled else "off"}-{api}-{h}'
            log = editor(name, ['0.capture', '0.resident', '0.play', '1.quit'],
                         JUDAS_GRAPHICS=api, JUDAS_EDITOR_AUTOTEST_PLAY_SIZE='1',
                         **({'JUDAS_EDITOR_AUTOTEST_1080':'1'} if h == 1080 else {}))
            assert 'finished 0' in log and 'failed=0' in log and 'diagnostics=0' in log
            expected[api,h] = verify(name, out/f'{name}.0.png', h, True, enabled)

    launch('export', [build/'judas_export', '--native', project, out/'game'], JUDAS_ENGINE_ROOT=str(ROOT))
    project.parent.rename(out/'source-away')
    (out/'game').rename(out/'relocated')
    players(out, cases, launch, expected)
    variants(build, out)


def players(out, cases, launch, expected):
    for api, h in cases:
        name = f'game-{api}-{h}'
        route = out / (name + '.route')
        route.write_text(f'FRAMES 26\nFRAME_SECONDS 0.016666667\nEXPECT_VIEWPORT {h*16//9} {h} 10\n'
                         f'SCREENSHOT 24 {out}/{name}.png\n')
        launch(name, [out/'relocated/judas'], JUDAS_GRAPHICS=api, JUDAS_TEST_SCRIPT=str(route),
               JUDAS_WINDOW_SIZE=f'{h*16//9}x{h}')
        actual = verify(name, out/f'{name}.png', h, False, True)
        assert max(abs(x-y) for a,b in zip(actual, expected[api,h]) for x,y in zip(a,b)) <= 10
    print('PASS editor negative controls, reopen and relocated standalone', flush=True)


if __name__ == '__main__':
    run(*(Path(arg).resolve() for arg in sys.argv[1:]))
