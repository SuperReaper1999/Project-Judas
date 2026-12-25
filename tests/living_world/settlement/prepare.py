"""Combine the existing market, pantry, memories and commitments in one save."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys

here = Path(__file__).resolve().parent
out = Path(sys.argv[1])
subprocess.run([sys.executable,'-B',here.parent/'barter/prepare.py',out],check=True)
project = out/'Community.judasproj'
identity = hashlib.sha256(b'Judas Community Settlement P11').hexdigest()
project.write_text('\n'.join(f'save-identity "{identity}"' if line.startswith('save-identity ')
    else line.replace('Market Day','Harvest Pact') for line in project.read_text().splitlines())+'\n')
assets = out/'Assets'
shutil.copyfile(here/'game.js',assets/'game.js')
for source in [here/'settlement.js',here.parent/'harvest/harvest.js']:
    shutil.copyfile(source,assets/source.name)
    key = hashlib.sha256(('Judas Community/'+source.name).encode()).hexdigest()[:32]
    (assets/(source.name+'.judasmeta')).write_text(f'JudasAssetMeta 1\nid "{key}"\ntype script\nsource "Harvest Pact"\n')
actions = [dict(id=name,considerations=[dict(fact='score',min=0,max=1,curve='linear')])
           for name in ['grow','eat','trade','travel','wait']]
definition = dict(version=1,name='Harvest pact',interval=.1,switchAdvantage=0,actions=actions)
(assets/'community.ai.js').write_text('export default '+json.dumps(definition,indent=2)+';\n')
scene = out/'Scenes/main.judas'
text = scene.read_text()
assert '301 "Mara - needs-based citizen"\n  position -6 0 0' in text
scene.write_text(text.replace('301 "Mara - needs-based citizen"\n  position -6 0 0',
                              '301 "Mara - Vale"\n  position -9 3 0').replace('Bed - rest target','Vale field'))
