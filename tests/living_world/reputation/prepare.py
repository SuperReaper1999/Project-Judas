"""Add a physical shutter and a derived behaviour to the P3 workshop."""
import hashlib
from pathlib import Path
import shutil
import subprocess
import sys

here = Path(__file__).resolve().parent
out = Path(sys.argv[1])
subprocess.run([sys.executable,'-B',here.parent/'social/prepare.py',out],check=True)
project = out/'Community.judasproj'
identity = hashlib.sha256(b'Judas Community Reputation P4').hexdigest()
project.write_text('\n'.join(f'save-identity "{identity}"' if x.startswith('save-identity ')
                   else x.replace('Community Conversation','Community Reputation') for x in project.read_text().splitlines())+'\n')
assets = out/'Assets'
(assets/'game.js').rename(assets/'conversation.js')
for name in ['conversation.js','reputation.js']:
    key = hashlib.sha256(('Judas Reputation/'+name).encode()).hexdigest()[:32]
    (assets/(name+'.judasmeta')).write_text(f'JudasAssetMeta 1\nid "{key}"\ntype script\nsource "Judas Reputation"\n')
shutil.copyfile(here/'resident.js',assets/'game.js')
shutil.copyfile(here/'reputation.js',assets/'reputation.js')
scene = out/'Scenes/main.judas'
text = scene.read_text()
start = text.index('object 220 "')
wall = text[start:text.index('\nend',start)]
shutter = wall.replace('220 "Stone garden wall"', '601 "Closed market shutter"')
shutter = shutter.replace('position 0 -3 0','position -7.8 2.2 0').replace('0.37 0.43 0.43','0.85 0.19 0.12')
shutter = shutter.replace('0.4,','0.2,').replace('1.55','0.55').replace('0.8,3.1','0.4,1.1')
assert 'position -7.8 2.2 0' in shutter and 'object 601 ' not in text
# Return to the original observation point after turning away.
marker = 'object 204 "North patrol target"\n  position 10 0 0'
assert marker in text
text = text.replace(marker,'object 204 "Return point"\n  position -3 -1 0')
scene.write_text(text+'\n'+shutter+'\nend\n')
