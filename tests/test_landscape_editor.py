"""Desktop regression. Run with BUILD_DIR NEW_OUTPUT_DIR [PROJECT.judasproj].

Runs stock Highlands and a freshly cooked colour-only variant by default.
An explicit project runs as supplied. Only copy authored files, never saves or preferences.
"""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]


def surface(path):
    # The lower central viewport contains ground in both default cameras.
    # Exclude UI, sky, blue player and thin yellow selection lines.
    with Image.open(path) as image:
        w, h = image.size
        crop = image.convert("RGB").crop((int(.27*w), int(.43*h), int(.65*w), int(.78*h)))
        pixels = crop.width * crop.height
        ground = sum(count for count, (r, g, b) in crop.getcolors(pixels)
                     if g > 30 and g > b * 1.18 and r < g and r > b)
    if ground < .2 * pixels:
        raise AssertionError(f"{path}: only {ground}/{pixels} ground pixels")
    return round(ground / pixels, 3)


def main(build, output, project=None):
    if project is not None:
        return exercise(build, output, project, False)
    output.mkdir()
    blank = output/'negative.png'
    image = Image.new('RGB', (640, 480), (100, 160, 215))
    image.paste((255, 230, 0), (180, 260, 420, 265))
    image.save(blank)
    try:
        surface(blank)
    except AssertionError:
        pass
    else:
        raise AssertionError('Sky and selection lines counted as terrain')
    base = build if (build/'SDK_MANIFEST.json').exists() else ROOT
    project = base/'projects/terrain_v2_workshop/terrain_v2_workshop.judasproj'
    for variant in ('textured', 'colour'):
        exercise(build, output/variant, project, variant == 'colour')


def exercise(build, output, project, colour):
    output.mkdir()
    game = output/'game'
    game.mkdir()
    for folder in ('Assets', 'Authoring', 'Scenes'):
        shutil.copytree(project.parent/folder, game/folder)
    shutil.copyfile(project, game/project.name)
    if colour:
        source = game/'Authoring/highlands.judasterrain2'
        data = json.loads(source.read_text())
        assert all(data['layerTextures'])
        data.update(layerTextures=[''] * 4, layerColours=[[.24, .65, .13]] * 4)
        source.write_text(json.dumps(data, separators=(',', ':')))
        subprocess.run([build/'judas_terrain_author', 'v2-native', source,
                        game/'Assets/terrain/highlands.judasmodel'], check=True, timeout=30)
    scene = game/re.search(r'startup-scene "([^"]+)"', project.read_text())[1]
    original = scene.read_bytes()
    asset = re.search(r'terrain.asset "([0-9a-f]{32})"', scene.read_text())[1]
    for backend in ('opengl', 'vulkan'):
        prefix = output/backend
        for suffix in ('0.play', '0.resident', '0.capture', '1.quit'):
            prefix.with_suffix('.'+suffix).touch()
        for cycle in (0, 1):
            prefix.with_suffix(f'.{cycle}.landscape').write_text(asset)
        env = {k: v for k, v in os.environ.items() if not k.startswith('JUDAS_')}
        env.update(JUDAS_SHADOWS='1', JUDAS_GRAPHICS=backend, SDL_AUDIODRIVER='dummy',
                   JUDAS_EDITOR_AUTOTEST=str(prefix), JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1')
        for kind in ('DATA', 'CACHE', 'CONFIG', 'STATE'):
            env[f'XDG_{kind}_HOME'] = str(output/kind)
        log = prefix.with_suffix('.log')
        with log.open('w') as out:
            subprocess.run([build/'judas_editor', game/project.name], env=env, cwd=output,
                           stdout=out, stderr=subprocess.STDOUT, check=True, timeout=90)
        text = log.read_text()
        for marker in ('Shadow maps: on', 'Vulkan backend:' if backend == 'vulkan' else 'created OpenGL',
                       'cycle 0 started', 'diagnostics=0', 'toolbar Stop activated: PASS',
                       'Play cycle returned to the unchanged document without a live image: PASS'):
            if marker not in text:
                raise AssertionError(f'{log}: missing {marker}')
        if scene.read_bytes() != original:
            raise AssertionError('Play changed the saved scene')
        samples = [surface(prefix.with_suffix('.'+s+'.png')) for s in ('0.edit', '0', '1.edit')]
        if abs(samples[0] - samples[2]) > .05:
            raise AssertionError(f'{prefix}: ground coverage changed after Stop: {samples}')
        print(output.name, backend, samples)


if __name__ == '__main__':
    main(*(Path(arg).resolve() for arg in sys.argv[1:]))
