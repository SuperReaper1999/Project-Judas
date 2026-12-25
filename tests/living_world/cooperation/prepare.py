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
identity = hashlib.sha256(b'Judas Community Cooperation P7').hexdigest()
project.write_text('\n'.join(f'save-identity "{identity}"' if line.startswith('save-identity ')
    else line.replace('Village Shifts','Garden Partners') for line in project.read_text().splitlines())+'\n')
assets = out/'Assets'
for name in ['game.js','cooperation.js']:
    shutil.copyfile(here/name,assets/name)
key = hashlib.sha256(b'Judas Community/cooperation.js').hexdigest()[:32]
(assets/'cooperation.js.judasmeta').write_text(f'JudasAssetMeta 1\nid "{key}"\ntype script\nsource "Garden Partners"\n')
scene = out/'Scenes/main.judas'
text = scene.read_text()
start = text.index('object 104 "Garden bench')
bed = text[start:text.index('\nend',start)+5]
other = bed.replace('104 "Garden bench - company target"', '106 "Garden west"').replace('position -4 -3','position -5.4 -3')
assert other.startswith('object 106') and 'object 106 ' not in text
scene.write_text(text.replace(bed,bed.replace('Garden bench - company target','Garden east')+'\n'+other))
actions = [dict(id=name,considerations=[dict(fact='score',min=0,max=1,curve='linear')])
           for name in ['plant','decline','work','eat','sleep','wait']]
definition = dict(version=1,name='Garden partners',interval=.1,switchAdvantage=0,actions=actions)
(assets/'community.ai.js').write_text('export default '+json.dumps(definition,indent=2)+';\n')
