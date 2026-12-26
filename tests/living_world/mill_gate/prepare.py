"""Generate an independent Mill Survey with one switchable eastern field gate."""
from pathlib import Path
import hashlib
import re
import shutil
import subprocess
import sys

here = Path(__file__).resolve().parent
out = Path(sys.argv[1])
subprocess.run([sys.executable, '-B', here.parent/'mill/prepare.py', out], check=True)
assets = out/'Assets'
(assets/'game.js').rename(assets/'mill.js')
meta = (assets/'game.js.judasmeta').read_text()
module_id = hashlib.sha256(b'Judas Mill Gate base module').hexdigest()[:32]
(assets/'mill.js.judasmeta').write_text(re.sub(r'^id ".*"$', f'id "{module_id}"', meta, flags=re.M))
shutil.copyfile(here/'game.js', assets/'game.js')
project = out/'Community.judasproj'
identity = hashlib.sha256(b'Judas Eastern Field Gate P14').hexdigest()
project.write_text(re.sub(r'^save-identity ".*"$', f'save-identity "{identity}"',
                          project.read_text().replace('Mill Survey','Eastern Field Gate').replace('hurt_guard','field_gate'), flags=re.M))
with (out/'Scenes/main.judas').open('a') as scene:
    scene.write('''
object 8000 "East mill - northern field gate"
position 135 1.2 -5
rotation 1 0 0 0
scale 1 1 1
render box
render.half-extents 1.2 1.2 .15
render.color .82 .40 .11
render.radius .5
render.alpha 1
render.secondary-color .8 .8 .8
render.secondary-alpha 1
render.mesh-asset ""
render.texture-asset ""
body static box
body.half-extents 1.2 1.2 .15
body.radius .5
body.mass 1
body.friction .6
body.restitution 0
body.initial-velocity 0 0 0
body.managed false
body.compound-count 0
end
''')
