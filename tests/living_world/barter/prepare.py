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
identity = hashlib.sha256(b'Judas Community Barter P10').hexdigest()
project.write_text('\n'.join(f'save-identity "{identity}"' if line.startswith('save-identity ')
    else line.replace('Village Shifts','Market Day') for line in project.read_text().splitlines())+'\n')
assets = out/'Assets'
for name in ['game.js','barter.js']:
    shutil.copyfile(here/name,assets/name)
key = hashlib.sha256(b'Judas Community/barter.js').hexdigest()[:32]
(assets/'barter.js.judasmeta').write_text(f'JudasAssetMeta 1\nid "{key}"\ntype script\nsource "Market Day"\n')
scene = out/'Scenes/main.judas'
text = scene.read_text()
actions = [dict(id=name,considerations=[dict(fact='score',min=0,max=1,curve='linear')])
           for name in ['trade','travel','wait']]
definition = dict(version=1,name='Market day',interval=.1,switchAdvantage=0,actions=actions)
(assets/'community.ai.js').write_text('export default '+json.dumps(definition,indent=2)+';\n')
for old,new in [('position -4.25 4 0','position 8 0 0'),('203 "South patrol target"\n  position 6 -4 0','203 "South patrol target"\n  position -0.7 0 0'),
                ('204 "North patrol target"\n  position 10 0 0','204 "North patrol target"\n  position 0.7 0 0'),('South patrol target','Vale stall'),
                ('North patrol target','Ridge stall')]:
    assert text.count(old)==1,old
    text=text.replace(old,new)
scene.write_text(text)
