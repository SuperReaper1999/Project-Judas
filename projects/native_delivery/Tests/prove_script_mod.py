"""Exercise a trusted replacement installed after Linux export, with an isolated fixed player."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess

from player_trace import require
from prove_editor_play import LAB, REPO


def check(build, root, isolate=False, backend='vulkan'):
    root.mkdir()
    env = dict(os.environ, XDG_DATA_HOME=str(root / 'user'), XDG_CONFIG_HOME=str(root / 'config'),
               XDG_CACHE_HOME=str(root / 'cache'), JUDAS_GRAPHICS=backend)

    env.pop('JUDAS_ENGINE_ROOT', None)

    def tool(*args, reject=False):
        result = subprocess.run([build / 'judas_mod', *args], env=env, capture_output=True,
                                text=True, timeout=120)
        require((result.returncode != 0) == reject, str(args) + result.stderr)
        require('TRUSTED_MOD_FIRED' not in result.stdout + result.stderr, 'gameplay ran during authoring')
        if reject:
            require(result.returncode == 1, 'expected normal rejection')
            print('REJECT', args[0], result.stderr.strip())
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
    game = root / 'Export'
    with (root / 'export.log').open('w') as output:
        subprocess.run([build / 'judas_export', project, game], env=env, stdout=output,
                       stderr=subprocess.STDOUT, check=True, timeout=900)
    game = game.rename(root / 'Relocated game')
    fixed = game / 'game.judasproj'
    binary = game / 'judas'
    original = hashlib.sha256(binary.read_bytes()).hexdigest()
    route = root / 'route.txt'
    route.write_text('FRAMES 10\nFRAME_SECONDS 0.016666667\nENTITY 13\n')

    def launch(label, expected, *args, diagnostic=None):
        command = [binary, *args]
        launch_env = dict(env, JUDAS_TEST_SCRIPT=str(route), PATH='/nonexistent',
                          XDG_CACHE_HOME=str(root / ('cold-' + label)))
        if isolate:
            # Mount only the player, store and input route from this checkout.
            # A relocated SDK can live outside the source tree. Hide both
            # locations after binding the game and its disposable data.
            sdk = build.parent if build.name == 'bin' else build
            hide_sdk = [] if sdk.is_relative_to(REPO) else ['--tmpfs', sdk]
            command = [shutil.which('bwrap'), '--ro-bind', '/', '/', '--tmpfs', '/tmp',
                       '--ro-bind-try', '/tmp/.X11-unix', '/tmp/.X11-unix', '--dev-bind', '/dev', '/dev',
                       '--proc', '/proc', '--ro-bind', game, '/tmp/game', '--bind', root / 'user', '/tmp/user',
                       '--ro-bind', route, '/tmp/input', '--tmpfs', REPO, *hide_sdk, '--chdir', '/tmp/game',
                       '--die-with-parent', '--', '/tmp/game/judas', *args]
            launch_env.update(HOME='/tmp', XDG_DATA_HOME='/tmp/user', XDG_CACHE_HOME='/tmp/cache',
                              XDG_CONFIG_HOME='/tmp/config', JUDAS_TEST_SCRIPT='/tmp/input')
        with (root / (label + '.log')).open('w') as log:
            run = subprocess.run(command, env=launch_env,
                                 cwd=game, stdout=log, stderr=subprocess.STDOUT, timeout=90)
        text = (root / (label + '.log')).read_text()
        require(run.returncode == (0 if expected else 1), label + ': ' + text[-500:])
        if not expected:
            require('mod session:' in text, 'missing mod diagnostic for ' + label)
        if diagnostic:
            require(diagnostic in text, label + ': ' + text[-500:])
        for phase in ('Firing', 'Ready'):
            require(text.count('JS: Pottery: ' + phase) == int(expected == 'mod'), label + ': ' + phase)
        if expected == 'mod':
            require(text.index('JS: Pottery: Firing') < text.index('JS: Pottery: Ready'), 'wrong UI order')
        require(text.count('JS: TRUSTED_MOD_FIRED') == int(expected == 'mod') and
                text.count('JS: BASE_FIRED') == int(expected == 'base'), label + ': wrong script')
        require(hashlib.sha256(binary.read_bytes()).hexdigest() == original, 'player changed')
        print('PASS', label, original)

    (root / 'user').mkdir(exist_ok=True)
    launch('before-install', 'base')
    tool('kit', project, kit, REPO / 'docs')
    tool('new', kit, mod, 'pottery-test')
    author = next(mod.glob('*.judasproj'))
    script = mod / 'Assets/pottery.js'
    script.write_text("""import {console, ui} from 'judas';
export default class {
    start() {
        let initial;
        queueAsyncTask(async () => { initial = await Promise.resolve(0); });
        queueAsyncTask.after(() => {
            this.elapsed = initial;
            this.phase = '';
            console.log('TRUSTED_MOD_FIRED');
        });
    }
    fixedUpdate(dt) { this.elapsed += dt; }
    uiUpdate() {
        const phase = this.elapsed < 0.08 ? 'Firing' : 'Ready';
        if (phase === this.phase) return;
        const sign = ui.get('browser_player').get('help');
        sign.text = 'Pottery: ' + phase;
        console.log(sign.text);
        this.phase = phase;
    }
}
""")
    source = script.read_bytes()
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
    tool('install', fixed, package)
    enable = ['enable', fixed, 'pottery-test', '1.0.0', sha]
    tool(*enable, reject=True)
    tool('prepare-native', fixed, reject=True)
    launch('untrusted', 'base')
    tool(*enable, '--trust-executable')
    require(sha + ' trusted=1' in tool('list', fixed), 'incorrect trust')
    launch('unprepared', None, diagnostic='Missing native module')
    tool('prepare-native', fixed, '--expect-hash', '0' * 64, reject=True)
    require(not list((root / 'user/judas/native-modules').glob('*.so')), 'wrong pin published code')
    prepared = tool('prepare-native', fixed, '--expect-hash', sha)
    require('Prepared package ' + sha in prepared, 'missing preparation receipt')
    print(prepared)
    require(script.read_bytes() == source and hashlib.sha256(package.read_bytes()).hexdigest() == sha,
            'preparation modified source or package')
    launch('trusted', 'mod')
    launch('no-mods', 'base', '--no-mods')
    # A valid prepared image must not override a game version change.
    original_project = fixed.read_bytes()
    stale = dict(contract, gameVersion='2.0.0')
    try:
        fixed.write_text(''.join('mod-contract ' + json.dumps(json.dumps(stale)) + '\n'
                                 if line.startswith('mod-contract ') else line
                                 for line in original_project.decode().splitlines(keepends=True)))
        launch('stale-game', None, diagnostic='incompatible game/contract')
        tool('prepare-native', fixed, '--expect-hash', sha, reject=True)
    finally:
        fixed.write_bytes(original_project)
    image, = (root / 'user/judas/native-modules').glob('*.so')
    receipt = image.with_suffix('.sha256')
    proof = receipt.read_text()
    require(len(proof) == 128 and ('judasMod_' + proof[:64]).encode() in image.read_bytes(),
            'missing ABI-specific module entry')
    receipt.write_text(proof[64:])
    launch('stale-receipt', None, diagnostic='Native mod ABI mismatch')
    receipt.write_text(('1' if proof[0] == '0' else '0') + proof[1:])
    launch('wrong-abi', None, diagnostic='Native mod ABI mismatch')
    tool('prepare-native', fixed)  # existing loadout workflow repairs an obsolete receipt
    require(receipt.read_text() == proof, 'preparation did not restore receipt')
    original_image = image.read_bytes()
    image.write_bytes(original_image + b'changed')
    launch('changed-cache', None)
    image.write_bytes(original_image)
    selected = root / 'user/judas/mods/astra-probe/Loadout/selected.json'
    prior = selected.read_bytes()
    invalid = json.loads(prior)
    invalid['selected'][0]['trustedHash'] = '0' * 64
    selected.write_text(json.dumps(invalid))
    launch('changed-trust', None)
    selected.write_bytes(prior)
    installed, = (selected.parents[1] / 'Installed').glob('*.judasmod')
    original_package = installed.read_bytes()
    installed.write_bytes(original_package + b'changed')
    launch('changed-package', None)
    installed.write_bytes(original_package)
    launch('restored', 'mod')
    env['JUDAS_TEST_SCRIPT'] = str(route)
    with (root / 'run.log').open('w') as log:
        subprocess.run([build / 'judas', project], env=env, stdout=log, stderr=subprocess.STDOUT,
                       check=True, timeout=120)
    text = (root / 'run.log').read_text()
    require(text.count('JS: TRUSTED_MOD_FIRED') == 1 and 'BASE_FIRED' not in text, 'wrong provider')
    tool('disable', fixed, 'pottery-test')
    launch('disabled', 'base')
    require(script.read_bytes() == source and hashlib.sha256(player.read_bytes()).hexdigest() == revision,
            'game or mod source changed')
    print('PASS preserved pottery source', hashlib.sha256(source).hexdigest())
    print('PASS exact trust and replacement startup', sha)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('tools', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--isolate', action='store_true')
    parser.add_argument('--backend', choices=('opengl', 'vulkan'), default='vulkan')
    args = parser.parse_args()
    check(args.tools.resolve(), args.output.resolve(), args.isolate, args.backend)
