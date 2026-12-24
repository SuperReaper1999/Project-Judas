"""Assemble an opt-in workshop using the stock scene and cast-checked movement."""
import hashlib
import shutil
import sys
from pathlib import Path

here = Path(__file__).resolve().parent
base = here.parents[1]/'projects/ai_workshop'
out = Path(sys.argv[1])
out.mkdir(parents=True)
assets = out/'Assets'
assets.mkdir()
(out/'Scenes').mkdir()
shutil.copyfile(base/'Scenes/main.judas',out/'Scenes/main.judas')
for item in ('hud.judasui','villager.png','game.js.judasmeta'):
    shutil.copyfile(base/'Assets'/item, assets/item)
    if not item.endswith('judasmeta'):
        shutil.copyfile(base/'Assets'/(item+'.judasmeta'),assets/(item+'.judasmeta'))
project = (base/'AI_Workshop.judasproj').read_text().splitlines()
identity = hashlib.sha256(b'Judas Community Workshop P1').hexdigest()
(out/'Community.judasproj').write_text('\n'.join(
    f'save-identity "{identity}"' if x.startswith('save-identity ') else
    'name "Community Workshop"' if x.startswith('name ') else x for x in project)+'\n')
shutil.copyfile(here/'community.js',assets/'game.js')
stock = (base/'Assets/game.js').read_text()
walk = stock[stock.index('const zero'):stock.index('const clamp=')]+stock[stock.index('const distance='):stock.index('const target=')]+stock[stock.index('/** Cast-checked'):stock.index('export default class')]
(assets/'walk.js').write_text("import {physics} from 'judas';\n"+walk.replace('function walk','export function walk'))
for name in ('memory.js','community.ai.js','walk.js'):
    if name!='walk.js':
        shutil.copyfile(here/name,assets/name)
    key = hashlib.sha256(('Judas Community Workshop/'+name).encode()).hexdigest()[:32]
    (assets/(name+'.judasmeta')).write_text(f'JudasAssetMeta 1\nid "{key}"\ntype script\nsource "Judas Community Workshop"\n')
