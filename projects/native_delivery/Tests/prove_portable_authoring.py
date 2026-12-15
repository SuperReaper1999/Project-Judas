"""Run from a disposable fixture directory with a read-only relocated SDK."""
import argparse
from contextlib import chdir
import hashlib
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile

from player_trace import require, rows
from prove_browser import play, probes
from prove_editor_play import LAB, REPO, toolbar


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def check_examples(root, sdk):
    inventory = json.loads((sdk / 'packaging/sdk-inventory.json').read_text())
    cache = root / 'checker-cache'
    projects = modules = 0
    for folder in inventory['directories']:
        if not folder.startswith('projects/'):
            continue
        sample = root / 'SDK examples' / folder
        shutil.copytree(sdk / folder, sample)
        project, = sample.glob('*.judasproj')
        count = sum(1 for _ in (sample / 'Assets').rglob('*.js.judasmeta'))
        result = subprocess.run([sdk / 'judas_script_check', project], cwd=root,
                                capture_output=True, text=True, timeout=180,
                                env=dict(os.environ, XDG_CACHE_HOME=str(cache)))
        expected = f'{count} registered script modules; 0 compile/link failures'
        require(result.returncode == 0 and any(line.startswith(expected) for line in result.stdout.splitlines()),
                f'{folder} failed: ' + result.stdout + result.stderr)
        projects += 1
        modules += count
        print('PASS installed checker', project.name, count, flush=True)
    require(modules and any(cache.rglob('*.so')), 'missing installed compiler output')
    print('PASS installed inventory', projects, 'projects,', modules, 'registered scripts', flush=True)


def prove(root, sdk):
    full = (sdk / 'SDK_MANIFEST.json').is_file()
    tools = sdk if full else sdk / 'bin'
    editor = tools / 'judas_editor'
    game = root / 'projects/browser_player_lab'
    project = game / 'Browser_Player_Lab.judasproj'
    motor = game / 'Assets/motor.js'
    original = motor.read_text()
    edited = original.replace('Player: WASD', 'Edited motor: WASD')
    require(edited != original, 'missing gameplay marker')
    for key in list(os.environ):
        if key.startswith('JUDAS_'):
            del os.environ[key]
    os.environ.update(JUDAS_GRAPHICS='vulkan', XDG_CACHE_HOME=str(root / 'private-cache'),
                      XDG_CONFIG_HOME=str(root / 'config'), XDG_DATA_HOME=str(root / 'user'),
                      XDG_STATE_HOME=str(root / 'state'))
    if full:
        manifest = json.loads((sdk / 'SDK_MANIFEST.json').read_text())
        require(manifest['preset'] in ('development', 'release') and (sdk / 'share/judas/player/link.json').is_file(),
                'expected a complete compiled SDK')
        check_examples(root, sdk)
    steps = [('cold', None), ('warm', None), ('edit', lambda: motor.write_text(edited))]
    for label, log, out in toolbar(editor, project, root / 'toolbar', steps, 'vulkan', installed=True):
        require('toolbar Play activated: PASS' in log and 'toolbar Stop activated: PASS' in log
                and 'without a live image: PASS' in log and 'FAIL' not in log, label)
        data, = [json.loads(line[line.index('{'):]) for line in log.splitlines() if '[native Play]' in line and '{' in line]
        expected = {'cold': ['Assets/motor.js', 'Assets/player.js'], 'warm': [], 'edit': ['Assets/motor.js']}
        require(sorted(data['built']) == expected[label] and data['warm'] == (label == 'warm'), str(data))
        require(('Edited motor: WASD' if label == 'edit' else 'Player: WASD') in out and
                'PLAYER_PROBE ' in out, 'incorrect Play behaviour')
        print('PASS installed toolbar', label, flush=True)
    motor.write_text(original)
    package = root / 'Impact'
    env = dict(os.environ, JUDAS_EDITOR_AUTOTEST=str(root / 'editor'),
               JUDAS_EDITOR_AUTOTEST_EXPORT=str(package), JUDAS_EDITOR_AUTOTEST_EXPORT_SAVED='1')
    with (root / 'export.log').open('w') as log:
        subprocess.run([editor, project], env=env, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=240)
    require('[editor export choice] Exported ' in (root / 'export.log').read_text(), 'editor export failed')
    if json.loads((sdk / 'BUILD_INFO.json').read_text()).get('vulkan'):
        require((package / 'engine/third_party/vulkan/PROVENANCE.json').is_file(), 'missing Vulkan notices')
    player = package / 'judas'
    identity = digest(player)
    require(json.loads((package / 'BUILD_PROVENANCE.json').read_text())['runtime_sha256'] == identity, 'player identity')
    symbols = subprocess.check_output(['nm', '-C', player], text=True)
    require('JudasCompiled::projectModules()' in symbols and 'JS_NewRuntime' not in symbols and
            'EnableNativePlay' not in symbols, 'unexpected packaged runtime')
    subprocess.run([tools / 'judas_export', project, package], check=True, timeout=240)
    require(digest(player) == identity, 'CLI and editor produced different players')
    print('PASS installed editor and CLI export', identity, flush=True)
    direct = root / 'source'
    direct.write_text('#!/bin/sh\nexec ' + shlex.join([str(tools / 'judas'), str(project)]) + '\n')
    direct.chmod(0o700)
    reference = play(root, direct)
    motor.write_text(original + '\nexport const pending = await Promise.resolve(1);\n')
    result = subprocess.run([tools / 'judas_export', project, package], capture_output=True, timeout=120)
    require(result.returncode == 1 and b'Assets/motor.js:' in result.stderr and digest(player) == identity,
            'bad edit did not preserve the last good export')
    shell = root / 'shell'
    shell.mkdir()
    (shell / 'dirname').symlink_to(shutil.which('dirname'))
    os.environ['PATH'] = str(shell)
    exported = play(root, root / 'PlayVulkan.sh')
    for name in ('start.log', 'load.log'):
        require(rows(reference / name) == rows(exported / name) and
                probes(reference / name) == probes(exported / name), 'different behaviour ' + name)
    for name in ('first.png', 'third.png', 'loaded.png', 'reset.png'):
        require(digest(reference / name) == digest(exported / name), 'different image ' + name)
    print('PASS strict failure, standalone launcher, 200 frames, save, reload, reset and four images')


def isolated(sdk, launcher, scratch, installed=False):
    with tempfile.TemporaryDirectory(dir=scratch, prefix='authoring-') as tmp:
        work = Path(tmp).resolve()
        tests = work / 'projects/native_delivery/Tests'
        tests.mkdir(parents=True)
        for name in (Path(__file__).name, 'player_trace.py', 'prove_browser.py', 'prove_editor_play.py'):
            shutil.copyfile(Path(__file__).with_name(name), tests / name)
        shutil.copytree(LAB, work / 'projects/browser_player_lab', ignore=shutil.ignore_patterns('Saves', '.cache'))
        if launcher:
            shutil.copy2(launcher, work / 'PlayVulkan.sh')
        else:
            script = work / 'PlayVulkan.sh'
            script.write_text('#!/bin/sh\nset -eu\ncd "$(dirname "$0")"\nexec ./Impact/judas\n')
            script.chmod(0o700)
        if installed:
            # A clean runner receives just the SDK and fixture. No engine checkout or user namespaces.
            require(not (REPO / 'CMakeLists.txt').exists() and (sdk / 'SDK_MANIFEST.json').is_file(),
                    'use --installed only on a separate test host without an engine checkout')
            with chdir(work):
                prove(work, sdk)
            return
        subprocess.run([
            'bwrap', '--ro-bind', '/', '/', '--tmpfs', '/tmp', '--ro-bind-try', '/tmp/.X11-unix', '/tmp/.X11-unix',
            '--dev-bind', '/dev', '/dev', '--proc', '/proc', '--bind', work, '/tmp/work',
            '--ro-bind', sdk, '/tmp/Moved SDK', '--tmpfs', REPO, '--chdir', '/tmp/work',
            '--setenv', 'XDG_CONFIG_HOME', '/tmp/work/config', '--setenv', 'XDG_DATA_HOME', '/tmp/work/user',
            '--setenv', 'XDG_STATE_HOME', '/tmp/work/state', '--die-with-parent', '--',
            sys.executable, '-Bu', (tests / Path(__file__).name).relative_to(work), '--inside', REPO,
        ], check=True, timeout=900)


if __name__ == '__main__':
    if sys.argv[1:2] == ['--inside']:
        require(REPO == Path('/tmp/work') and not (Path(sys.argv[2]) / 'CMakeLists.txt').exists(),
                'expected a disposable fixture with the checkout hidden')
        prove(REPO, Path('/tmp/Moved SDK'))
    else:
        parser = argparse.ArgumentParser(description=__doc__)
        parser.add_argument('--installed', action='store_true', help='run on a separate host with no checkout')
        existing = lambda s: Path(s).resolve(strict=True)
        parser.add_argument('sdk', type=existing)
        parser.add_argument('launcher', type=existing, nargs='?')
        parser.add_argument('scratch', type=existing)
        args = parser.parse_args()
        isolated(args.sdk, args.launcher, args.scratch, args.installed)
