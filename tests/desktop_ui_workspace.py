"""Run with the workspace guard, a desktop build or SDK, and a fresh evidence directory."""
import os
from pathlib import Path
import shutil
import subprocess
import sys


def check(build, directory, api, size):
    project = directory / 'workshop'
    shutil.copytree(Path(__file__).resolve().parents[1] / 'projects/browser_player_lab', project)
    (project / '.ui-workspace-fixture').touch()
    path = project / 'Browser_Player_Lab.judasproj'
    env = {k: v for k, v in os.environ.items() if not k.startswith('JUDAS_')}
    env.update(JUDAS_GRAPHICS=api, SDL_AUDIODRIVER='dummy', XDG_CONFIG_HOME=str(directory / 'config'),
               XDG_DATA_HOME=str(directory / 'data'), XDG_STATE_HOME=str(directory / 'state'),
               XDG_CACHE_HOME=str(directory / 'cache'))
    if size == '1920x1080':
        env['JUDAS_EDITOR_AUTOTEST_1080'] = '1'

    def run(name, args, **options):
        target = directory / (name + '.log')
        with target.open('w') as log:
            subprocess.run(args, env=dict(env, **options), stdout=log, stderr=subprocess.STDOUT,
                           timeout=210, check=True)
        return target.read_text()

    text = run('editor', [build / 'judas_editor', path], JUDAS_EDITOR_AUTOTEST=str(directory / 'author'),
               JUDAS_EDITOR_AUTOTEST_COMMANDS='ui-workspace')
    assert '[drawable] ' + size in text and ('renderer=Vulkan' in text) == (api == 'vulkan'), text[-1600:]
    assert 'undo recovered draft: PASS' in text and 'scene redo and save: PASS' in text and 'FAIL' not in text, text[-1600:]
    for proof in ('unsaved HUD blocks Play', 'missing material blocks Play', 'discard missing material without scene mutation'):
        assert proof + ': PASS' in text, text[-1600:]
    assert 'element_5' in (project / 'Assets/ui/menu.judasui').read_text()
    assert "HUD label and anchor saved outside scene history: PASS" in text, directory
    assert "Points 0" in (project / 'Assets/ui/hud.judasui').read_text()
    print('PASS', api, size, 'authoring', flush=True)


def play_and_export(build, directory):
    from PIL import Image
    project = directory / 'workshop'
    path = project / 'Browser_Player_Lab.judasproj'
    env = {k: v for k, v in os.environ.items() if not k.startswith('JUDAS_')}
    env.update(SDL_AUDIODRIVER='dummy', XDG_CONFIG_HOME=str(directory / 'config'),
               XDG_DATA_HOME=str(directory / 'data'), XDG_STATE_HOME=str(directory / 'state'),
               XDG_CACHE_HOME=str(directory / 'cache'))
    def run(name, args, **options):
        target = directory / (name + '.log')
        with target.open('w') as log:
            subprocess.run(args, cwd=directory, env=dict(env, **options), stdout=log, stderr=subprocess.STDOUT,
                           timeout=240, check=True)
        return target.read_text()

    for backend in ('opengl', 'vulkan'):
        prefix = directory / ('reopen-' + backend)
        for marker in ('0.capture', '0.resident', '0.play', '1.quit'):
            Path(f'{prefix}.{marker}').touch()
        text = run(prefix.name, [build / 'judas_editor', path], JUDAS_GRAPHICS=backend,
                   JUDAS_EDITOR_AUTOTEST=str(prefix), JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1')
        assert 'cycle 0 started' in text and 'finished 0' in text and 'failed=0' in text, text[-800:]
    run('export', [build / 'judas_export', '--native', path, directory / 'cooked'])
    game = directory / 'relocated'
    (directory / 'cooked').rename(game)
    hidden = directory / 'source-hidden'
    project.rename(hidden)
    try:
        for backend in ('opengl', 'vulkan'):
            for width, height in ((1280,720), (390,844)):
                key = f'{backend}-{width}x{height}'
                script = directory / (key + '.txt')
                images = [directory / f'{key}-{step}.png' for step in range(4)]
                script.write_text(f"""FRAMES 44
FRAME_SECONDS 0.016666667
SCREENSHOT 8 {images[0]}
POINTER_DOWN {width//2} {height//2} 11
POINTER_UP {width//2} {height//2} 13
SCREENSHOT 18 {images[1]}
ACTION ui_activate 1 20 22
SCREENSHOT 25 {images[2]}
ACTION ui_down 1 27 29
ACTION ui_right 1 31 33
SCREENSHOT 38 {images[3]}
""")
                text = run(key, [game / 'judas'], JUDAS_TEST_SCRIPT=str(script),
                           JUDAS_GRAPHICS=backend, JUDAS_WINDOW_SIZE=f'{width}x{height}')
                assert ('renderer=Vulkan' in text) == (backend == 'vulkan')
                captures = [Image.open(image).convert('RGB') for image in images]
                assert all(im.size == (width,height) for im in captures)
                scale = min(width/1280, height/720)
                def sample(im, x, y):
                    return im.getpixel((int(width/2+x*scale), int(height/2+y*scale)))
                toggle = [min(sample(im,-145,-11)) > 215 for im in captures]
                slider = [sample(im,55,64) for im in captures]
                print(key, toggle, slider, flush=True)
                assert toggle == [False, True, False, False], key
                assert slider[3][1] > slider[2][1] + 50, key
                # Objective stays top-left. Score was explicitly re-anchored
                # bottom-right with zero offset. Its original site must clear.
                for x,y in ((-600,-323), (492,322)):
                    red, green, blue = sample(captures[0], x, y)
                    assert 8 < red < 32 and red < green < blue < 60, key
                red, green, blue = sample(captures[0], 475, -323)
                assert not (8 < red < 32 and red < green < blue < 60), key
    finally:
        hidden.rename(project)


if __name__ == '__main__':
    build, output = (Path(x).resolve() for x in sys.argv[1:])
    for backend in ('opengl', 'vulkan'):
        for resolution in ('1280x720', '1920x1080'):
            check(build, output / (backend + resolution), backend, resolution)
    play_and_export(build, output / "opengl1280x720")
