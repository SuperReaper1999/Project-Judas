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
identity = hashlib.sha256(b'Judas Community Commons P8').hexdigest()
project.write_text('\n'.join(f'save-identity "{identity}"' if line.startswith('save-identity ')
    else line.replace('Village Shifts','Village Store') for line in project.read_text().splitlines())+'\n')
assets = out/'Assets'
for name in ['game.js','commons.js']:
    shutil.copyfile(here/name,assets/name)
key = hashlib.sha256(b'Judas Community/commons.js').hexdigest()[:32]
(assets/'commons.js.judasmeta').write_text(f'JudasAssetMeta 1\nid "{key}"\ntype script\nsource "Village Store"\n')
scene = out/'Scenes/main.judas'
text = scene.read_text()
start = text.index('object 301 "Mara')
actor = text[start:text.index('\nend', start)+5]
for identity, position, colour in [('303 "Jo"', '-3 1', '0.4 1 0.5'), ('304 "Ren"', '-9 -3', '0.3 0.8 1')]:
    assert 'object '+identity[:3]+' ' not in text
    text += '\n'+actor.replace('301 "Mara - needs-based citizen"',identity).replace(
        'position -6 0 0','position '+position+' 0').replace('render.color 1 0.9 0.74','render.color '+colour)+'\n'
scene.write_text(text)
actions = [dict(id=name,considerations=[dict(fact='score',min=0,max=1,curve='linear')])
           for name in ['share','keep','collect','wait']]
definition = dict(version=1,name='Village store',interval=.1,switchAdvantage=0,actions=actions)
(assets/'community.ai.js').write_text('export default '+json.dumps(definition,indent=2)+';\n')
