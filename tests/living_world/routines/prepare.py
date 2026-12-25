"""Assemble a separate village without changing earlier projects or save identities."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys

here = Path(__file__).resolve().parent
out = Path(sys.argv[1])
subprocess.run([sys.executable,'-B',here.parent/'commitments/prepare.py',out],check=True)
project = out/'Community.judasproj'
identity = hashlib.sha256(b'Judas Community Routines P6').hexdigest()
project.write_text('\n'.join(f'save-identity "{identity}"' if line.startswith('save-identity ')
    else line.replace('Community Promises','Village Shifts') for line in project.read_text().splitlines())+'\n')
assets = out/'Assets'
for name in ['game.js','routine.js']:
    shutil.copyfile(here/name,assets/name)
key = hashlib.sha256(b'Judas Community/routine.js').hexdigest()[:32]
(assets/'routine.js.judasmeta').write_text(f'JudasAssetMeta 1\nid "{key}"\ntype script\nsource "Village Shifts"\n')
actions = [dict(id=name,considerations=[dict(fact='score',min=0,max=1,curve='linear')])
           for name in ['deliver','work','eat','sleep','wait']]
definition = dict(version=1,name='Village shifts',interval=.1,switchAdvantage=0,actions=actions)
(assets/'community.ai.js').write_text('export default '+json.dumps(definition,indent=2)+';\n')
