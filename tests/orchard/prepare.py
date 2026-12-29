"""Build an independent Orchard Shift source project in a fresh directory."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil

here = Path(__file__).resolve().parent
base = here.parents[1] / 'projects/ai_workshop'


def prepare(out, full=False, audit=False):
    out.mkdir(parents=True)
    assets = out / 'Assets'
    assets.mkdir()
    (out / 'Scenes').mkdir()
    for name in ['hud.judasui', 'villager.png']:
        for suffix in ['', '.judasmeta']:
            shutil.copyfile(base / 'Assets' / (name + suffix), assets / (name + suffix))
    shutil.copyfile(here / 'game.js', assets / 'game.js')
    shutil.copyfile(base / 'Assets/game.js.judasmeta', assets / 'game.js.judasmeta')
    hud = assets / 'hud.judasui'
    hud.write_text(hud.read_text().replace('LITTLE HAVEN | Utility AI Workshop', 'Orchard Shift'))
    identity = hashlib.sha256(f'Orchard Shift 1 {full}'.encode()).hexdigest()
    bindings = [('market', 'F'), ('save_game', 'K'), ('load_game', 'L')]
    keys = '1 3 ' + ''.join(f'"{name}" 0 1 "key:{key}" 1 0 ' for name, key in bindings)
    project = out / 'Orchard.judasproj'
    project.write_text('JudasProject 1\nname "Orchard Shift"\neditor-2d "true"\n'
                       'startup-scene "Scenes/main.judas"\nassets-dir "Assets"\n'
                       'scenes-dir "Scenes"\nsaves-dir "Saves"\n'
                       f'save-identity "{identity}"\ninput-map {json.dumps(keys)}\n')

    # Borrow only the workshop's sprite, body and HUD templates.
    source = (base / 'Scenes/main.judas').read_text()
    blocks = {int(b.split()[1]): b for b in re.findall(r'^object .*?^end$', source, re.M | re.S)}
    settings = source.split('object 1 ')[0].replace('Little Haven - Utility AI Workshop', 'Orchard Shift')
    props = json.dumps(json.dumps(dict(full=full, audit=audit)))
    controller = blocks[1].replace('Workshop gameplay', 'Orchard Shift').replace('"{}"', props)
    parts = [settings, controller, blocks[2].replace('Workshop HUD', 'Market board'), blocks[10]]

    def sprite(template, key, label, x, y, color, size):
        block = re.sub('^object .*', f'object {key} "{label}"', blocks[template])
        block = re.sub('^  position .*', f'  position {x} {y} 0', block, flags=re.M)
        block = re.sub('^  render.color .*', f'  render.color {color}', block, flags=re.M)
        return re.sub(r'\[[-.0-9]+,[-.0-9]+\]', f'[{size}]', block, count=1)

    for i in range(32):
        x, y = (i % 8 - 3.5) * 3.3, 3.9 - 2.35 * (i // 8)
        parts.append(sprite(11, 20+i, 'Path', x, y, '0.47 0.45 0.32', '2.9,0.5'))
        parts.append(sprite(11, 60+i, 'Fruit', x-1.23, y, '0.95 0.49 0.21', '0.4,0.7'))
        bin_sprite = sprite(11, 100+i, 'Market bin', x+1.35, y, '0.47 0.80 0.89', '0.45,0.8')
        body = blocks[301].split('  body kinematic planar')[1]
        parts.append(bin_sprite[:-3] + '  body static planar' + body)
        parts.append(sprite(301, 200+i, f'Picker {i+1}', x-.75, y, '1 0.92 0.78', '0.8,1.5'))
    (out / 'Scenes/main.judas').write_text('\n\n'.join(parts) + '\n')
    return project


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('out', type=Path)
    parser.add_argument('--full', action='store_true')
    args = parser.parse_args()
    print(prepare(args.out, args.full))
