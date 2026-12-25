"""Build a separate game using the P1 workshop art, movement and ledger."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys

here = Path(__file__).resolve().parent
out = Path(sys.argv[1])
subprocess.run([sys.executable,'-B',here.parent/'prepare.py',out],check=True)
project = out/'Community.judasproj'
identity = hashlib.sha256(b'Judas Community Commitments P5').hexdigest()
project.write_text('\n'.join(f'save-identity "{identity}"' if x.startswith('save-identity ')
                   else x.replace('Community Workshop','Community Promises') for x in project.read_text().splitlines())+'\n')
assets = out/'Assets'
shutil.copyfile(here/'game.js',assets/'game.js')
shutil.copyfile(here/'goals.js',assets/'goals.js')
key = hashlib.sha256(b'Judas Community/goals.js').hexdigest()[:32]
(assets/'goals.js.judasmeta').write_text(f'JudasAssetMeta 1\nid "{key}"\ntype script\nsource "Community Promises"\n')
scene = out/'Scenes/main.judas'
text = scene.read_text()
old = 'object 302 "Eli - damage-driven guard"\n  position 7 -1 0'
assert old in text
scene.write_text(text.replace(old,'object 302 "Eli - recipient"\n  position -4.25 4 0'))
actions = [dict(id=name,considerations=[dict(fact='score',min=0,max=1,curve='linear')])
           for name in ['pursue','wait','thank','decline']]
definition = dict(version=1,name='Personal priorities',interval=.1,switchAdvantage=0,actions=actions)
(assets/'community.ai.js').write_text('export default '+json.dumps(definition,indent=2)+';\n')
