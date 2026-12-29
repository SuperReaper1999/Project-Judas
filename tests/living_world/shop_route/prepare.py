"""Build a single courier lane from the existing 3D Mill Survey assets."""
import hashlib
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
out = Path(sys.argv[1])
out.mkdir(parents=True)
(out/'Assets').mkdir()
(out/'Scenes').mkdir()
with tempfile.TemporaryDirectory() as temp:
    base = Path(temp)/'survey'
    subprocess.run([sys.executable, '-B', here.parent/'mill/prepare.py', base], check=True)
    for name in ('Community.judasproj', 'Scenes/main.judas', 'Assets/game.js.judasmeta',
                 'Assets/hud.judasui', 'Assets/hud.judasui.judasmeta',
                 'Assets/schedule.js', 'Assets/schedule.js.judasmeta'):
        shutil.copyfile(base/name, out/name)
shutil.copyfile(here/'game.js', out/'Assets/game.js')
project = out/'Community.judasproj'
identity = hashlib.sha256(b'Judas Shop Route').hexdigest()
project.write_text(re.sub(r'^save-identity ".*"$', f'save-identity "{identity}"',
                          project.read_text().replace('Mill Survey', 'Shop Route'), flags=re.M))
scene = out/'Scenes/main.judas'
old = scene.read_text()
blocks = {int(b.split()[1]): b for b in re.findall(r'^object .*?^end$', old, re.M|re.S)}
parts = [old.split('object 1 ')[0].replace('Mill Survey', 'Shop Route')]
parts.extend(blocks[i] for i in [1, 2, 3, 4, 500, 501, 502, 503, *range(620, 628), *range(635, 639), 640])
parts.append(blocks[301].replace('Grower', 'Bread courier').replace('position -9 0.76 -2',
    'position -7 0.76 -5').removesuffix('end') + '''nav.agent.enabled "1"
nav.agent.avoidance "0"
nav.agent.profile "0"
nav.agent.areas "18446744073709551615"
nav.agent.costs ""
nav.agent.speed "6"
nav.agent.arrival "0.2"
nav.agent.cornerDistance "0.2"
nav.agent.repathSeconds "60"
end''')
parts.append('''object 8000 "Sliding shop gate"
position -3.5 0.8 -5
rotation 1 0 0 0
scale 1 1 1
render box
render.half-extents .4 .8 6
render.color .8 .35 .1
render.radius .5
render.alpha 1
render.secondary-color .8 .8 .8
render.secondary-alpha 1
render.mesh-asset ""
render.texture-asset ""
nav.obstacle.enabled "0"
nav.obstacle.cylinder "0"
nav.obstacle.halfExtents ".4 1 6"
nav.obstacle.radius "0.5"
nav.obstacle.height "2"
nav.obstacle.updateDistance "0.1"
end

object 8001 "Shop lane"
position -3 0 -5
rotation 1 0 0 0
scale 1 1 1
nav.surface.enabled "1"
nav.surface.includeDynamic "0"
nav.surface.profile "0"
nav.surface.sources "18446744073709551615"
nav.surface.halfExtents "7 3 2"
nav.surface.cellSize "0.2"
nav.surface.cellHeight "0.1"
nav.surface.tileSize "32"
nav.surface.minRegion "1"
nav.surface.simplification "1.3"
nav.surface.asset ""
end''')
scene.write_text('\n\n'.join(parts)+'\n')
subprocess.run([Path(sys.argv[2]).resolve(), project, 'Scenes/main.judas'], check=True)
