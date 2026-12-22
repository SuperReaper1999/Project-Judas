"""Desktop regression. Run with BUILD_DIR NEW_OUTPUT_DIR [PROJECT.judasproj].

Uses the stock textured Highlands by default. An optional green colour-only
fixture may be supplied. Only copy authored files, never saves or preferences.
"""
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
                     if g > 30 and g > b * 1.18 and r < g * 1.25 and r > b)
    if ground < .2 * pixels:
        raise AssertionError(f"{path}: only {ground}/{pixels} ground pixels")
    return round(ground / pixels, 3)


def main(build, output, project=ROOT/'projects/terrain_v2_workshop/terrain_v2_workshop.judasproj'):
    output.mkdir()
    game = output/'game'
    game.mkdir()
    for folder in ('Assets', 'Authoring', 'Scenes'):
        shutil.copytree(project.parent/folder, game/folder)
    shutil.copyfile(project, game/project.name)
    scene = game/re.search(r'startup-scene "([^"]+)"', project.read_text())[1]
    original = scene.read_bytes()
    asset = re.search(r'terrain.asset "([0-9a-f]{32})"', scene.read_text())[1]
    for backend in ('opengl', 'vulkan'):
        prefix = output/backend
        for suffix in ('0.play', '0.resident', '0.capture', '1.quit'):
            prefix.with_suffix('.'+suffix).touch()
        for cycle in (0, 1):
            prefix.with_suffix(f'.{cycle}.landscape').write_text(asset)
        env = dict(os.environ, JUDAS_GRAPHICS=backend, SDL_AUDIODRIVER='dummy',
                   JUDAS_EDITOR_AUTOTEST=str(prefix), JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1')
        for kind in ('DATA', 'CACHE', 'CONFIG', 'STATE'):
            env[f'XDG_{kind}_HOME'] = str(output/kind)
        log = prefix.with_suffix('.log')
        with log.open('w') as out:
            subprocess.run([build/'judas_editor', game/project.name], env=env, cwd=ROOT,
                           stdout=out, stderr=subprocess.STDOUT, check=True, timeout=90)
        text = log.read_text()
        for marker in ('Vulkan backend:' if backend == 'vulkan' else 'created OpenGL',
                       'cycle 0 started', 'diagnostics=0', 'toolbar Stop activated: PASS',
                       'Play cycle returned to the unchanged document without a live image: PASS'):
            if marker not in text:
                raise AssertionError(f'{log}: missing {marker}')
        if scene.read_bytes() != original:
            raise AssertionError('Play changed the saved scene')
        print(backend, [surface(prefix.with_suffix('.'+s+'.png'))
                        for s in ('0.edit', '0', '1.edit')])


if __name__ == '__main__':
    main(*(Path(arg).resolve() for arg in sys.argv[1:]))
