"""One metallic counter crosses a doorway at x=0. Compare with the probe removed."""
import os
from pathlib import Path
import shutil
import subprocess
import sys

from PIL import Image, ImageChops, ImageStat
from desktop_material_wetness import ROOT, prepare


def fixture(build, out):
    project = prepare(out)
    assets = project.parent/'Assets'
    (assets/'clay-0.judasmat').write_text(
        'JudasMaterial 1\nmodel 1\nbase .85 .85 .85 1\nmetallic .94\nroughness .12\n')
    # Flat RGBE panorama with warm walls and a bright window on the back wall.
    hdr = out/'room.hdr'
    hdr.write_bytes(b'#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 64 +X 128\n'+
                    b''.join(bytes((190,205,245,131) if 84<x<89 and 19<y<32
                                   else (210,74,24,128))
                             for y in range(64) for x in range(128)))
    env = assets/'room.judasenv'
    subprocess.run([build/'judas_environment_bake',hdr,env,'128','64'],check=True)
    Path(str(env)+'.judasmeta').write_text(
        'JudasAssetMeta 1\nid "00000000000000000000000000062000"\ntype environment\nsource ""\n')
    scene = project.parent/'Scenes/main.judas'
    text = scene.read_text().split('object 14 "')[0]
    pieces = [('Counter', '0 1 0', '3.8 .09 1.3'),
              ('Back', '-3 2 -4.1', '3 2 .1'), ('Wall', '-6 2 0', '.1 2 4'),
              ('Door left', '0 2 -2.85', '.1 2 1.15'),
              ('Door right', '0 2 1.75', '.06 2 .05'),
              ('Lintel', '0 3.5 0', '.1 .5 1.7')]
    for i,(label,pos,size) in enumerate(pieces):
        text += f'''object {14+i} "{label}"
 position {pos}
 rotation 1 0 0 0
 scale 1 1 1
 render box
 render.half-extents {size}
 render.radius .5
 render.color .65 .55 .45
 render.alpha 1
 render.secondary-color 1 1 1
 render.secondary-alpha 1
 render.mesh-asset ""
 render.texture-asset ""
'''
        if i == 0:
            text += ' render.materials "1 \\"00000000000000000000000000061000\\" 0"\n'
        text += 'end\n'
    scene.write_text(text)
    shutil.copyfile(ROOT/'projects/browser_player_lab/Assets/player.js',assets/'player.js')
    return project, scene


def game_rect(image):
    # The fixture's HUD marks the rendered game, including letterboxing. Locate
    # it independently of the effect under test or the size of any editor dock.
    corners = []
    for colour in ('red', 'lime', 'blue', 'yellow'):
        distance = ImageChops.difference(image, Image.new('RGB', image.size, colour))
        box = distance.convert('L').point(lambda d: 255 if d < 3 else 0).getbbox()
        assert box and 5 <= box[2] - box[0] <= 50 and 5 <= box[3] - box[1] <= 50, (colour, box)
        corners.append(box)
    tl, tr, bl, br = corners
    assert tl[0] == bl[0] and tr[2] == br[2] and tl[1] == tr[1] and bl[3] == br[3], corners
    assert abs((br[2] - tl[0]) / (br[3] - tl[1]) - 16/9) < .01, corners
    return tl[0], tl[1], br[2], br[3]


def verify(out, api, h):
    def sample(image, x, y):
        cx,cy = round(image.width*x),round(image.height*y)
        return round(ImageStat.Stat(image.crop((cx-2,cy-2,cx+3,cy+3))).mean[0])
    def read(name):
        image = Image.open(out/f'{name}.png').convert('RGB')
        assert image.size == (h*16//9,h)
        return image

    tag = f'{api}-{h}'
    room, off = read(f'room-{tag}.0'), read(f'off-{tag}.0')
    area = game_rect(room)
    assert game_rect(off) == area
    diff = ImageChops.difference(room, off).crop(area)
    # Identical points on the counter in both the editor and the relocated player.
    samples = (.36, .48, .57)
    editor = [sample(diff, x, .59) for x in samples]
    game = read(f'game-{tag}')
    player = [sample(game, x, .59) for x in samples]
    print(tag, 'editor difference',editor,'player red',player,flush=True)
    assert editor[0]>70 and 15<editor[1]<editor[0]-15 and editor[2]<=1
    assert player[0]>90 and player[2]+15<player[1]<player[0]-15 and player[2]<35


def run(build,out):
    out.mkdir()
    project,scene = fixture(build,out)
    env = {k:v for k,v in os.environ.items() if not k.startswith('JUDAS_')}
    env.update(SDL_AUDIODRIVER='dummy', XDG_DATA_HOME=str(out/'data'),
               XDG_CACHE_HOME=str(out/'cache'), XDG_CONFIG_HOME=str(out/'config'))

    def launch(name, cmd, **opts):
        log = out/(name+'.log')
        with log.open('w') as f:
            subprocess.run(cmd,env=dict(env,**opts),stdout=f,stderr=subprocess.STDOUT,
                           check=True,timeout=180)
        return log.read_text()

    def editor(name,marks,**opts):
        for mark in marks:
            (out/f'{name}.{mark}').touch()
        return launch(name,[build/'judas_editor',project],JUDAS_ENGINE_ROOT=str(ROOT),
                      JUDAS_EDITOR_AUTOTEST=str(out/name),JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1',**opts)

    assert 'room probe settings and history: PASS' in editor('author',['0.room'])
    saved = (out/'author.0.saved.judas').read_text()
    assert 'room-probe "00000000000000000000000000062000"' in saved
    for mode in ('off','room'):
        if mode == 'room':
            scene.write_text(saved)
        for api in ('opengl','vulkan'):
            for h in (720,1080):
                name = f'{mode}-{api}-{h}'
                log = editor(name,['0.capture','0.resident','0.play','1.quit'],
                             JUDAS_GRAPHICS=api,JUDAS_EDITOR_AUTOTEST_PLAY_SIZE='1',
                             **({'JUDAS_EDITOR_AUTOTEST_1080':'1'} if h==1080 else {}))
                assert 'finished 0' in log and 'failed=0' in log and 'diagnostics=0' in log
                assert ('Vulkan backend:' if api=='vulkan' else 'API=OpenGL') in log
                print(name,flush=True)
    launch('export',[build/'judas_export','--native',project,out/'game'],JUDAS_ENGINE_ROOT=str(ROOT))
    project.parent.rename(out/'source-away')
    (out/'game').rename(out/'relocated')
    for api in ('opengl','vulkan'):
        for h in (720,1080):
            name = f'game-{api}-{h}'
            route = out/(name+'.route')
            route.write_text(f'FRAMES 105\nFRAME_SECONDS 0.016666667\nEXPECT_VIEWPORT {h*16//9} {h} 30\n'
                             f'SCREENSHOT 95 {out}/{name}.png\n')
            log = launch(name,[out/'relocated/judas'],JUDAS_GRAPHICS=api,JUDAS_TEST_SCRIPT=str(route),
                         JUDAS_WINDOW_SIZE=f'{h*16//9}x{h}')
            assert ('Vulkan backend:' if api=='vulkan' else 'API=OpenGL') in log
            verify(out,api,h)


if __name__=='__main__':
    run(*(Path(arg).resolve() for arg in sys.argv[1:]))
