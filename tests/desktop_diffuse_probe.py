"""Bake a small PBR alcove, measure an unlit-by-the-lamp strip across its edge."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

from PIL import Image, ImageStat
from desktop_material_wetness import ROOT, prepare
from desktop_room_probe import game_rect


def fixture(build, out):
    project = prepare(out)
    assets = project.parent/'Assets'
    shutil.copyfile(ROOT/'projects/browser_player_lab/Assets/player.js', assets/'player.js')
    scene = project.parent/'Scenes/main.judas'
    text = scene.read_text().split('object 14 "')[0].replace(
        'ambient 0.16 0.17 0.19', 'ambient .025 .025 .025\n  sun-enabled false')
    # Front surface at z=-1 is 3.5m or more from the light (range 3.2).
    for i, (label, pos, half, mat) in enumerate((
            ('Receiver', '0 2 -1.1', '4 2 .1', 61000),
            ('Return wall', '-4.1 2 1', '.1 2 2', 61001),
            ('Opposite', '4.1 2 1', '.1 2 2', 61000),
            ('Ceiling', '0 4.1 1', '4 .1 2', 61000))):
        slot = json.dumps(f'1 "{mat:032d}" 0')
        text += f'''object {14+i} "{label}"
 position {pos}
 rotation 1 0 0 0
 scale 1 1 1
 render box
 render.half-extents {half}
 render.radius .5
 render.color 1 1 1
 render.materials {slot}
 render.alpha 1
 render.secondary-color 1 1 1
 render.secondary-alpha 1
 render.mesh-asset ""
 render.texture-asset ""
end
'''
    text += '''object 18 "Static lamp"
 position -3 2 2.5
 rotation 1 0 0 0
 scale 1 1 1
 light point
 light.color 1 1 1
 light.range 3.2
 light.intensity 80
end
'''
    scene.write_text(text)
    material = 'JudasMaterial 1\nmodel 1\nroughness .9\nbase '
    (assets/'clay-0.judasmat').write_text(material+'.75 .75 .75 1\n')
    wall = assets/'clay-1.judasmat'
    args = '-1.9 2 -.5 1.9 1.95 1.5 .8 18 14 15 16 17'.split()

    def bake(name, source=scene, params=args, bad=False):
        target = out/(name+'.judas')
        run = subprocess.run([build/'judas_diffuse_bake', source, assets, target, *params],
                             text=True, capture_output=True, timeout=20)
        if bad:
            assert run.returncode == 1 and not target.exists(), name
            print(name, run.stderr.strip(), flush=True)
            return
        assert run.returncode == 0, run.stderr
        return target

    for name, colour in [('blue', '.01 .01 .9'), ('red', '.9 .01 .01')]:
        wall.write_text(material+colour+' 1\n')
        baked = bake(name)
        assert bake(name+'-again', baked).read_bytes() == baked.read_bytes()
        rgb = list(map(float, baked.read_text().split('diffuse-probe-v1 ')[1].splitlines()[0].split()))
        z = rgb[13:16]
        print(name, '+Z E/pi', z, flush=True)
        assert z[2 if name=='blue' else 0] > z[1]+.03
        shutil.copyfile(wall, out/(name+'.judasmat'))

    def faces(path):
        fields = path.read_text().split('diffuse-probe-v1 ')[1].splitlines()[0].split()
        return list(map(float, fields[7:]))

    # Isolate one wall, then vary flux, metallic and visibility independently.
    one = args[:8]+['15']
    lit = faces(bake('lit', params=one))
    assert max(lit)>.03 and lit[:3]==[0]*3  # no light from +X
    variant = out/'variant.judas'
    variant.write_text(text.replace('light.intensity 80','light.intensity 40'))
    half = faces(bake('half', variant, one))
    assert max(abs(a-2*b) for a,b in zip(lit,half)) < 1e-6
    wall.write_text(wall.read_text()+'metallic 1\n')
    assert faces(bake('metal', params=one)) == [0]*18
    shutil.copyfile(out/'red.judasmat', wall)
    # Opaque black screen between the point and the wall.
    variant.write_text(text.replace('position 4.1 2 1','position -3.5 2 1').replace(
        'render.color 1 1 1\n render.materials '+json.dumps(f'1 "{61000:032d}" 0'),
        'render.color 0 0 0\n render.materials '+json.dumps(f'1 "{61000:032d}" 0')))
    assert faces(bake('blocked', variant, one+['16'])) == [0]*18
    print('Reload stability, direction, half flux, metallic and occlusion passed', flush=True)

    red = (out/'red.judas').read_text()
    line = next(s for s in red.splitlines() if 'diffuse-probe-v1' in s)
    for case, value in [('nonfinite','nan'), ('negative','-1'), ('overflow','10001'), ('short','')]:
        bad = out/'invalid.judas'
        bad.write_text(red.replace(line, line.rsplit(' ',1)[0]+' '+value))
        bake(case, bad, bad=True)
    bake('bad-volume', params=args[:3]+['0']+args[4:], bad=True)
    bake('too-many', params=args[:8]+['14']*33, bad=True)
    bake('bad-source', params=args+['13'], bad=True)
    wall.write_text('broken')
    bake('bad-material', bad=True)
    shutil.copyfile(out/'red.judasmat', wall)
    # Control: identical red scene, only the optional coefficient line removed.
    (out/'off.judas').write_text(red.replace(line+'\n',''))
    return project, scene, wall


def measure(path, h, editor):
    image = Image.open(path).convert('RGB')
    assert image.size == (h*16//9, h)
    if editor:
        image = image.crop(game_rect(image))
    def sample(x):
        u, v = round(x*image.width), round(.55*image.height)
        return [round(c, 2) for c in ImageStat.Stat(image.crop((u-3,v-3,u+4,v+4))).mean]
    return [sample(x) for x in (.38, .48, .60)]


def run(build, out, bake_only, motion_only):
    out.mkdir()
    project, scene, wall = fixture(build, out)
    if bake_only:
        return
    env = {k:v for k,v in os.environ.items() if not k.startswith('JUDAS_')}
    env.update(SDL_AUDIODRIVER='dummy', XDG_DATA_HOME=str(out/'data'),
               XDG_CACHE_HOME=str(out/'cache'), XDG_CONFIG_HOME=str(out/'config'))

    def launch(name, cmd, **opts):
        log = out/(name+'.log')
        with log.open('w') as f:
            subprocess.run(cmd, env=dict(env, **opts), stdout=f, stderr=subprocess.STDOUT,
                           check=True, timeout=240)
        data = log.read_text()
        if 'JUDAS_GRAPHICS' in opts:
            assert ('Vulkan backend:' if opts['JUDAS_GRAPHICS']=='vulkan' else 'API=OpenGL') in data
        return data

    matrix = [(api,h,f'{api}-{h}') for api in ('opengl','vulkan') for h in (720,1080)]
    results = {}
    if motion_only:
        # A non-participating grey panel moves at runtime. It cannot affect
        # the bake and its front face remains beyond direct lamp range.
        script = project.parent/'Assets/player.js'
        script.write_text(script.read_text().replace('import {input,','import {entity,input,').replace(
            'this.state.time+=dt;', 'this.state.time+=dt;if(this.state.time>.5 && !this.moved){'
            'entity(19).transform={position:{x:1.8,y:1.5,z:-.85}};this.moved=true;console.log("MOVED_PANEL");}'))
        for mode in ('off','blue','red'):
            data = (out/(mode+'.judas')).read_text()
            panel = data.split('object 14 "Receiver"')[1].split('\nend')[0]
            panel = panel.replace('position 0 2 -1.1','position -1.8 1.5 -.85').replace(
                'render.half-extents 4 2 0.1','render.half-extents .84 .98 .03').replace(
                'render.color 1 1 1','render.color .35 .35 .35')
            scene.write_text(data+'\nobject 19 "Moving sample"'+panel+'\nend\n')
            shutil.copyfile(out/('blue.judasmat' if mode=='blue' else 'red.judasmat'), wall)
            launch('export-'+mode,[build/'judas_export','--native',project,out/'game'],JUDAS_ENGINE_ROOT=str(ROOT))
            project.parent.rename(out/'source-away')
            dest = out/('relocated-'+mode)
            (out/'game').rename(dest)
            for api,h,tag in matrix:
                name = f'move-{mode}-{tag}'
                route = out/(name+'.route')
                route.write_text(f'FRAMES 50\nFRAME_SECONDS 0.016666667\nEXPECT_VIEWPORT {h*16//9} {h} 15\n'
                                 f'SCREENSHOT 20 {out}/{name}-in.png\nSCREENSHOT 45 {out}/{name}-out.png\n')
                log = launch(name,[dest/'judas'], JUDAS_GRAPHICS=api, JUDAS_TEST_SCRIPT=str(route),
                             JUDAS_WINDOW_SIZE=f'{h*16//9}x{h}')
                assert 'MOVED_PANEL' in log
                before, after = [measure(out/f'{name}-{phase}.png',h,False) for phase in ('in','out')]
                print(name, 'panel', before[0], '->', after[2], flush=True)
                assert before[2][0] > after[2][0]+5 and after[0][0]>before[0][0]+5
                results[name] = (before[0],after[2])
            (out/'source-away').rename(project.parent)
        for _,_,tag in matrix:
            off,blue,red = [results[f'move-{mode}-{tag}'] for mode in ('off','blue','red')]
            assert red[0][0]>blue[0][0]+10 and blue[0][2]>red[0][2]+10
            assert red[1]==blue[1]==off[1]==off[0]
        return

    for mode in ('off', 'blue', 'red'):
        shutil.copyfile(out/(mode+'.judas'), scene)
        shutil.copyfile(out/('blue.judasmat' if mode=='blue' else 'red.judasmat'), wall)
        for api,h,tag in matrix:
            name = f'{mode}-{tag}'
            for mark in ('0.capture','0.resident','0.play','1.quit'):
                (out/f'{name}.{mark}').touch()
            log = launch(name, [build/'judas_editor',project], JUDAS_ENGINE_ROOT=str(ROOT),
                         JUDAS_EDITOR_AUTOTEST=str(out/name), JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1',
                         JUDAS_GRAPHICS=api, JUDAS_EDITOR_AUTOTEST_PLAY_SIZE='1',
                         **({'JUDAS_EDITOR_AUTOTEST_1080':'1'} if h==1080 else {}))
            assert 'finished 0' in log and 'failed=0' in log and 'diagnostics=0' in log
            results[name] = measure(out/f'{name}.0.png',h,True)
            print(name, results[name], flush=True)
    for _,_,tag in matrix:
        off, blue, red = [results[f'{mode}-{tag}'] for mode in ('off','blue','red')]
        assert red[0][0]>blue[0][0]+12 and blue[0][2]>red[0][2]+12
        assert red[0][0]>red[1][0]+4 and red[1][0]>off[1][0]+4
        for row in (red,blue):
            assert max(abs(a-b) for a,b in zip(row[2],off[2]))<=1

    launch('export',[build/'judas_export','--native',project,out/'game'],JUDAS_ENGINE_ROOT=str(ROOT))
    project.parent.rename(out/'source-away')
    (out/'game').rename(out/'relocated')
    for api,h,tag in matrix:
        name = f'game-{tag}'
        route = out/(name+'.route')
        route.write_text(f'FRAMES 40\nFRAME_SECONDS 0.016666667\nEXPECT_VIEWPORT {h*16//9} {h} 30\n'
                         f'SCREENSHOT 35 {out}/{name}.png\n')
        launch(name,[out/'relocated/judas'], JUDAS_GRAPHICS=api, JUDAS_TEST_SCRIPT=str(route),
               JUDAS_WINDOW_SIZE=f'{h*16//9}x{h}')
        game = measure(out/f'{name}.png',h,False)
        print(name, game, flush=True)
        assert game[0][0]>game[1][0]+4 and game[1][0]>game[2][0]+4
        assert game[0][0]>game[0][2]+12


if __name__=='__main__':
    run(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), '--bake-only' in sys.argv, '--motion-only' in sys.argv)
