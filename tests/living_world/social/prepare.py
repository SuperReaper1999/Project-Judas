"""Generate a separate workshop using P2's mapped NPCs, LOS colliders and HUD."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys

here = Path(__file__).resolve().parent
out = Path(sys.argv[1])
subprocess.run([sys.executable,'-B',here.parent/'witness/prepare.py',out],check=True)
project = out/'Community.judasproj'
identity = hashlib.sha256(b'Judas Community Conversation P3').hexdigest()
project.write_text('\n'.join(f'save-identity "{identity}"' if x.startswith('save-identity ')
                   else x.replace('Community Witness','Community Conversation') for x in project.read_text().splitlines())+'\n')
assets = out/'Assets'
shutil.copyfile(here/'resident.js',assets/'game.js')
shutil.copyfile(here/'accounts.js',assets/'accounts.js')
key = hashlib.sha256(b'Judas Community Conversation/accounts.js').hexdigest()[:32]
(assets/'accounts.js.judasmeta').write_text(f'JudasAssetMeta 1\nid "{key}"\ntype script\nsource "Judas Community Conversation"\n')
scene = out/'Scenes/main.judas'
text = scene.read_text().replace('position -7 3 0','position 0 -3 0')
start = text.index('object 302 "')
eli = text[start:text.index('\nend',start)]
assert 'position 7 -1 0' in eli
ada = eli.replace('302 "Eli - damage-driven guard"', '304 "Ada"').replace('script.0.id 2','script.0.id 4')
assert '304 "Ada"' in ada
text = text.replace(eli,eli.replace('position 7 -1 0','position -3 -1 0'))
scene.write_text(text.replace('Jo - behind wall','Jo - witness')+'\n'+ada.replace('position 7 -1 0','position -6 -4 0')+'\nend\n')
hud = assets/'hud.judasui'
lines = hud.read_text().splitlines()
lines[1] = '1280 720 1 1 0 8'
label = lines[-3]
lines = lines[:-3]+[label.replace('"npc301"',f'"npc{301+i}"').replace('-126 1200 34',f'{-132+31*i} 1200 30') for i in range(4)]
hud.write_text('\n'.join(lines)+'\n')
actions = [dict(id=name,weight=weight,considerations=[dict(fact='score',min=0,max=1,curve='linear')])
           for name,weight in [('tell',1),('approach',1),('leave',1),('wait',0.1)]]
definition = dict(version=1,name='Conflicting reports',interval=.1,switchAdvantage=0,actions=actions)
(assets/'community.ai.js').write_text('export default '+json.dumps(definition,indent=2)+';\n')
