"""Exercise a trusted replacement through the Linux source player in a fresh store."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

from player_trace import require
from prove_editor_play import LAB, REPO


def check(build, root):
    root.mkdir()
    env = dict(os.environ, XDG_DATA_HOME=str(root / 'user'), XDG_CONFIG_HOME=str(root / 'config'),
               XDG_CACHE_HOME=str(root / 'cache'), JUDAS_GRAPHICS='vulkan')

    def tool(*args, reject=False):
        result = subprocess.run([build / 'judas_mod', *args], env=env, capture_output=True,
                                text=True, timeout=120)
        require((result.returncode != 0) == reject, str(args) + result.stderr)
        return result.stdout.strip()

    base, kit, mod = root / 'Base', root / 'Kit', root / 'Mod'
    shutil.copytree(LAB, base, ignore=shutil.ignore_patterns('Saves', '.cache'))
    project = next(base.glob('*.judasproj'))
    player = base / 'Assets/player.js'
    player.write_text("import {console} from 'judas';\nexport default class {start(){console.log('BASE_FIRED');}}\n")
    revision = hashlib.sha256(player.read_bytes()).hexdigest()
    target = dict(kind='script', value='90481f408c86d8ad91932aa411cd4da1')
    contract = dict(format=1, enabled=True, executable=True, game='astra-probe', gameVersion='1.0.0',
                    version='1.0.0', registries=tool('registries', project), additions=['script', 'scene'],
                    published={}, behaviors={}, extensions={}, editableSources=[],
                    replacements={'player': dict(target=target, revision=revision, interface={})})
    project.write_text(project.read_text().rstrip() + '\nmod-contract ' + json.dumps(json.dumps(contract)) + '\n')
    tool('kit', project, kit, REPO / 'docs')
    tool('new', kit, mod, 'velocity-test')
    author = next(mod.glob('*.judasproj'))
    script = mod / 'Assets/hello.js'
    script.write_text(player.read_text().replace('BASE_FIRED', 'TRUSTED_MOD_FIRED'))
    asset = tool('identity', author, 'd4f30d12e04041478850fae92b4fd812')
    script.with_suffix('.js.judasmeta').write_text(f'JudasAssetMeta 1\nid "{asset}"\ntype script\nsource ""\n')
    manifest = mod / 'mod.json'
    data = json.loads(manifest.read_text())
    replacement = dict(target='player', revision=revision, provider=dict(kind='script', value=asset))
    data.update(executable=True, license='CC0-1.0', replacements=[replacement])
    manifest.write_text(json.dumps(data))
    package = root / 'test.judasmod'
    tool('package', author, package)
    sha = hashlib.sha256(package.read_bytes()).hexdigest()
    tool('install', project, package)
    enable = ['enable', project, 'velocity-test', '1.0.0', sha]
    tool(*enable, reject=True)
    tool(*enable, '--trust-executable')
    require(sha + ' trusted=1' in tool('list', project), 'incorrect trust')
    route = root / 'route.txt'
    route.write_text('FRAMES 10\nFRAME_SECONDS 0.016666667\nENTITY 13\n')
    env['JUDAS_TEST_SCRIPT'] = str(route)
    with (root / 'run.log').open('w') as log:
        subprocess.run([build / 'judas', project], env=env, stdout=log, stderr=subprocess.STDOUT,
                       check=True, timeout=120)
    text = (root / 'run.log').read_text()
    require(text.count('JS: TRUSTED_MOD_FIRED') == 1 and 'BASE_FIRED' not in text, 'wrong provider')
    print('PASS exact trust and replacement startup', sha)


if __name__ == '__main__':
    check(*(Path(p).resolve() for p in sys.argv[1:]))
