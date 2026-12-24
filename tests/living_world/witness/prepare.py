"""Build the separate witness variant from the unchanged P1 workshop assets."""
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
identity = hashlib.sha256(b'Judas Community Witness P2').hexdigest()
project.write_text('\n'.join(f'save-identity "{identity}"' if x.startswith('save-identity ')
                   else x.replace('Community Workshop','Community Witness') for x in project.read_text().splitlines())+'\n')
assets = out/'Assets'
shutil.copyfile(here/'resident.js',assets/'game.js')
shutil.copyfile(here/'evidence.js',assets/'evidence.js')
key = hashlib.sha256(b'Judas Community Witness/evidence.js').hexdigest()[:32]
(assets/'evidence.js.judasmeta').write_text(f'JudasAssetMeta 1\nid "{key}"\ntype script\nsource "Judas Community Witness"\n')
scene = out/'Scenes/main.judas'
text = scene.read_text()

def block(number):
    start = text.index(f'object {number} "')
    return text[start:text.index('\nend',start)]

coordinator = block(1)
script = coordinator[coordinator.index('  scripts '):]
wall = block(220)
body = wall[wall.index('  body static'):]
mara, eli, store = block(301), block(302), block(101)
third = mara.replace('301 "Mara - needs-based citizen"', '303 "Jo - behind wall"').replace('-6 0 0','-5 3 0')
text = text.replace(coordinator+'\nend\n','').replace(wall,wall.replace('position 0 -3 0','position -7 3 0'))
text = text.replace(store,store+'\n'+body.replace('1.55','0.4'))
text = text.replace(mara,mara.replace('position -6 0 0','position -9 0 0')+'\n'+script)
text = text.replace(eli,eli+'\n'+script.replace('script.0.id 1','script.0.id 2'))
scene.write_text(text+'\n'+third+'\n'+script.replace('script.0.id 1','script.0.id 3')+'\nend\n')
hud = assets/'hud.judasui'
lines = hud.read_text().splitlines()
lines[1] = '1280 720 1 1 0 7'
label = lines.pop()
for i in range(3):
    lines.append(label.replace('"status"',f'"npc{301+i}"').replace('-126 1200 114',f'{-126+36*i} 1200 34'))
hud.write_text('\n'.join(lines)+'\n')
# Keep the decision asset editable by the standard AI authoring tab.
definition = assets/'community.ai.js'
data = json.loads(definition.read_text().split('export default ')[1].strip().rstrip(';'))
data['actions'].append(dict(data['actions'][0],id='investigate'))
definition.write_text('export default '+json.dumps(data,indent=2)+';\n')
