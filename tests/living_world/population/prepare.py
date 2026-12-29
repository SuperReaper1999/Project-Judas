"""Place independent Harvest Pacts along the survey route."""
import argparse
import hashlib
from pathlib import Path
import re
import shutil
import subprocess
import sys

here = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('out',type=Path)
parser.add_argument('--extended',action='store_true',help='Eight towns with two slots per tick')
args = parser.parse_args()
out = args.out
count = 8 if args.extended else 3
subprocess.run([sys.executable,'-B',here.parent/'settlement/prepare.py',out],check=True)
project = out/'Community.judasproj'
label = 'Long Valley Survey' if args.extended else 'Valley Survey'
identity = hashlib.sha256(b'Judas Long Valley 8' if args.extended else b'Judas Community Population P12').hexdigest()
project.write_text('\n'.join(f'save-identity "{identity}"' if line.startswith('save-identity ')
    else line.replace('Harvest Pact',label) for line in project.read_text().splitlines())+'\n')
assets = out/'Assets'
for name in ['game.js','schedule.js']:
    shutil.copyfile(here/name,assets/name)
if args.extended:
    schedule = assets/'schedule.js'
    source = schedule.read_text()
    if source.count('export const count=3,') != 1:
        raise ValueError('Missing survey roster size')
    schedule.write_text(source.replace('export const count=3,',f'export const count={count},'))
key = hashlib.sha256(b'Judas Community/schedule.js').hexdigest()[:32]
(assets/'schedule.js.judasmeta').write_text(f'JudasAssetMeta 1\nid "{key}"\ntype script\nsource "Valley Survey"\n')
scene = out/'Scenes/main.judas'
text = scene.read_text().replace('next-id 1000',f'next-id {count*1000}')
blocks=re.findall(r'^object .*?^end$',text,re.M|re.S)
for i in range(1,count):
    for block in blocks:
        key=int(block.split()[1])
        if key<10:
            continue
        copy=block.replace(f'object {key} ',f'object {key+1000*i} ',1)
        copy=re.sub(r'^  position (\S+)',lambda m:'  position '+str(float(m[1])+72*i),copy,count=1,flags=re.M)
        text+='\n'+copy+'\n'
# Continue the public road between towns. No new colliders in the surveyed lanes.
for i in range(count-1):
    for key,width in [(10,26),(11,25)]:
        block=next(b for b in blocks if b.startswith(f'object {key} '))
        gap=block.replace(f'object {key} ',f'object {count*1000-200+2*i+key} ',1)
        gap=gap.replace('position 0 0 0',f'position {36+i*72} 0 0')
        gap=gap.replace(f'[{width},',f'[{72-width},')
        text+='\n'+gap+'\n'
scene.write_text(text)
