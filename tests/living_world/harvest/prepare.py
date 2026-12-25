"""Re-use the Village Shifts project, cast movement and routine helpers."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys

here = Path(__file__).resolve().parent
out = Path(sys.argv[1])
subprocess.run([sys.executable,'-B',here.parent/'routines/prepare.py',out],check=True)
project = out/'Community.judasproj'
identity = hashlib.sha256(b'Judas Community Harvest P9').hexdigest()
project.write_text('\n'.join(f'save-identity "{identity}"' if line.startswith('save-identity ')
    else line.replace('Village Shifts','Village Harvest') for line in project.read_text().splitlines())+'\n')
assets = out/'Assets'
for name in ['game.js','harvest.js']:
    shutil.copyfile(here/name,assets/name)
key = hashlib.sha256(b'Judas Community/harvest.js').hexdigest()[:32]
(assets/'harvest.js.judasmeta').write_text(f'JudasAssetMeta 1\nid "{key}"\ntype script\nsource "Village Harvest"\n')
scene = out/'Scenes/main.judas'
text = scene.read_text()
scene.write_text(text.replace('Bed - rest target','West plot').replace('Garden bench - company target','East plot'))
actions = [dict(id=name,considerations=[dict(fact='score',min=0,max=1,curve='linear')])
           for name in ['grow','eat','wait']]
definition = dict(version=1,name='Village harvest',interval=.1,switchAdvantage=0,actions=actions)
(assets/'community.ai.js').write_text('export default '+json.dumps(definition,indent=2)+';\n')
