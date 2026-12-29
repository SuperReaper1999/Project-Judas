"""Run with BUILD FRESH_OUTPUT on a Vulkan-capable desktop build, under the storage guard."""
import os
from pathlib import Path
import subprocess
import sys

from PIL import Image, ImageStat
from desktop_room_probe import ROOT, fixture, game_rect

LEFT, RIGHT, GLOBAL = (f'{n:032d}' for n in (62000, 62001, 62002))
MODES = [('opengl', 720), ('vulkan', 720), ('opengl', 1080), ('vulkan', 1080), ('portable', 720)]


def prepare(build, out):
    project, scene = fixture(build, out)
    project.write_text(project.read_text().rstrip() + '\nexport-asset-policy "closure"\n')
    assets = project.parent/'Assets'
    for name, key, rgb in [('east', RIGHT, (18, 64, 230)), ('outside', GLOBAL, (20, 155, 25))]:
        hdr = out/f'{name}.hdr'
        hdr.write_bytes(b'#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 64 +X 128\n' +
                        bytes((*rgb, 128))*8192)
        env = assets/f'{name}.judasenv'
        subprocess.run([build/'judas_environment_bake', hdr, env, '128', '64'], check=True)
        Path(str(env)+'.judasmeta').write_text(
            f'JudasAssetMeta 1\nid "{key}"\ntype environment\nsource ""\n')
    # Extend the counter beyond both boxes. Mirror the shell on the right.
    text = scene.read_text().replace('3.8 .09 1.3', '5.6 .09 1.3').replace('next-id 20', 'next-id 22')
    text = text.replace('  linear-rendering true', f'  linear-rendering true\n  environment "{GLOBAL}"')
    # The single-room fixture has a doorpost directly between camera and seam.
    # Move the near jamb behind the camera and extend its lintel.
    text = text.replace('position 0 2 1.75', 'position 0 2 7.1')
    text = text.replace('position 0 3.5 0', 'position 0 3.5 2.7')
    text = text.replace('render.half-extents .1 .5 1.7', 'render.half-extents .1 .5 4.4')
    shell = text[text.index('object 15 '):text.index('object 17 ')]
    scene.write_text(text + shell.replace('object 15 "Back"', 'object 20 "East back"')
                     .replace('object 16 "Wall"', 'object 21 "East wall"')
                     .replace('position -3 ', 'position 3 ').replace('position -6 ', 'position 6 '))
    motor = assets/'motor.js'
    # Exercise actual presentation cameras at known poses regardless of motor settling.
    motor.write_text(motor.read_text().replace('world.setView({position,rotation},70);', '''
    const x=2*(input.axis('roll')+input.axis('throttle'));
    // The HUD fits 16:9 inside the Game dock, but perspective uses the whole
    // viewport. Keep the same vertical field of view inside the HUD crop.
    const v=world.viewport;
    const fit=v.width>0 && 9*v.width<16*v.height ? 16*v.height/(9*v.width) : 1;
    const fov=fit===1 ? 70 : 2*Math.atan(Math.tan(35*Math.PI/180)*fit)*180/Math.PI;
    world.setView({position:{x,y:1.55,z:6},rotation},fov);'''))
    return project, scene


def sample(im, x=.5):
    cx, cy = round(im.width*x), round(im.height*.59)
    return tuple(round(v) for v in ImageStat.Stat(im.crop((cx-2, cy-2, cx+3, cy+3))).mean)


def verify(im, label):
    # The same metal must show global, west, crossfade, east, then global.
    points = [sample(im, x) for x in (.08,.36,.488,.5,.512,.64,.92)]
    print(label, points, flush=True)
    a, west, l, middle, r, east, b = points
    assert west[0] > west[2]+50 and east[2] > east[0]+50
    assert l[0]-8 > middle[0] > r[0]+8 and l[2]+8 < middle[2] < r[2]-8
    # The tone curve is nonlinear. Require contributions from both endpoints
    # and no green global spike where weights are complementary.
    assert east[0]+30 < middle[0] < west[0]-20
    assert west[2]+30 < middle[2] < east[2]-20
    assert middle[1] <= max(west[1],east[1])+3
    for exterior in (a,b):
        assert exterior[1] > max(exterior[0],exterior[2])+30


def run(build, out):
    out.mkdir()
    project, scene = prepare(build, out)
    env = {k:v for k,v in os.environ.items() if not k.startswith('JUDAS_')}
    env.update(SDL_AUDIODRIVER='dummy', XDG_DATA_HOME=str(out/'data'),
               XDG_CACHE_HOME=str(out/'cache'), XDG_CONFIG_HOME=str(out/'config'))

    def launch(tag, command, reject=None, **options):
        path = out/f'{tag}.log'
        with path.open('w') as log:
            result = subprocess.run(command, env=dict(env, **options), stdout=log,
                                    stderr=subprocess.STDOUT, timeout=300)
        text = path.read_text()
        if reject:
            assert result.returncode and reject in text, text[-1600:]
        else:
            assert result.returncode == 0, text[-1600:]
        return text

    def editor(tag, marks, **options):
        for mark in marks:
            (out/f'{tag}.{mark}').touch()
        return launch(tag, [build/'judas_editor',project], JUDAS_ENGINE_ROOT=str(ROOT),
                      JUDAS_EDITOR_AUTOTEST=str(out/tag), JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1',
                      **options)

    log = editor('author', ['0.room','0.second-room'])
    assert 'room probe settings and history: PASS' in log
    saved = (out/'author.0.saved.judas').read_text()
    assert f'room-probe "{LEFT}"' in saved and f'room2-probe "{RIGHT}"' in saved
    assert f'environment "{GLOBAL}"' in saved
    for tag, invalid, expected in [
        ('bad-size',saved.replace(next(line for line in saved.splitlines() if 'room2-half-size' in line),
                                  '  room2-half-size -1 2 7'), 'invalid room probe'),
        ('bad-id',saved.replace(RIGHT, 'broken'), 'invalid room probe'),
        ('missing',saved.replace(RIGHT, f'{62999:032d}'), f'{62999:032d}'),
        ('wrong-type',saved.replace(RIGHT, f'{61000:032d}'), 'wrong-type')]:
        scene.write_text(invalid)
        launch(tag, [build/'judas_export','--native',project,out/tag], reject=expected,
               JUDAS_ENGINE_ROOT=str(ROOT))
        assert not (out/tag/'judas').exists()
        print(tag, 'rejected', flush=True)

    def options(api):
        if api == 'portable':
            return dict(JUDAS_GRAPHICS='opengl', JUDAS_GL_PROFILE='portable')
        return dict(JUDAS_GRAPHICS=api)

    def capture(tag, api, h):
        log = editor(tag, ['0.capture','0.resident','0.play','1.quit'],
                     JUDAS_EDITOR_AUTOTEST_PLAY_SIZE='1', **options(api),
                     **({'JUDAS_EDITOR_AUTOTEST_1080':'1'} if h==1080 else {}))
        assert 'finished 0' in log and 'failed=0' in log and 'diagnostics=0' in log
        assert ('Vulkan backend:' if api=='vulkan' else 'API=OpenGL') in log
        im = Image.open(out/f'{tag}.0.png').convert('RGB')
        assert im.size == (h*16//9,h)
        return im.crop(game_rect(im))

    scene.write_text(saved.replace(LEFT,'').replace(GLOBAL,''))
    only = capture('second-alone','opengl',720)
    assert sample(only,.64)[2] > sample(only,.36)[2]+60
    scene.write_text(saved)
    for api,h in MODES:
        tag = f'editor-{api}-{h}'
        verify(capture(tag,api,h),tag)
    launch('export',[build/'judas_export','--native',project,out/'game'],JUDAS_ENGINE_ROOT=str(ROOT))
    for name in ('room', 'east', 'outside'):
        path = Path('Assets')/f'{name}.judasenv'
        assert (out/'game'/path).read_bytes() == (project.parent/path).read_bytes()
    project.parent.rename(out/'source-away')
    (out/'game').rename(out/'relocated')
    for api,h in MODES:
        tag = f'player-{api}-{h}'
        route = out/f'{tag}.route'
        stops = [(12,'west'),(19,'door'),(26,'east'),(33,'back')]
        route.write_text(f'FRAMES 36\nFRAME_SECONDS 0.016666667\nEXPECT_VIEWPORT {h*16//9} {h} 10\n'
                         'AXIS roll -1 0 15\nAXIS throttle 1 22 29\nAXIS roll -1 29 36\n' +
                         ''.join(f'SCREENSHOT {frame} {out}/{tag}-{pose}.png\n' for frame,pose in stops))
        log = launch(tag,[out/'relocated/judas'],JUDAS_TEST_SCRIPT=str(route),
                     JUDAS_WINDOW_SIZE=f'{h*16//9}x{h}', **options(api))
        assert ('Vulkan backend:' if api=='vulkan' else 'API=OpenGL') in log
        images = [Image.open(out/f'{tag}-{pose}.png').convert('RGB') for _,pose in stops]
        assert all(im.size == (h*16//9,h) for im in images)
        verify(images[1],tag)
        west,door,east,back = map(sample,images)
        print(tag,'crossing',west,door,east,back,flush=True)
        assert west[0] > west[2]+50 and east[2] > east[0]+50
        assert max(abs(a-b) for a,b in zip(west,back)) <= 2


if __name__ == '__main__':
    run(*(Path(arg).resolve() for arg in sys.argv[1:]))
