"""Guarded opt-in desktop smoke: python3 tests/desktop_sdk_workflow.py SDK NEW_OUTPUT."""
import hashlib
import json
import math
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent


def main(sdk, out):
    out.mkdir()
    info = json.loads((sdk/'BUILD_INFO.json').read_text())
    print(info['source_revision'], info['build_id'],
          hashlib.sha256((sdk/'SHA256SUMS').read_bytes()).hexdigest(), flush=True)
    subprocess.run([sys.executable, HERE/'physics_runner.py', sdk], check=True)
    installed = shutil.which('node')
    if not installed:
        raise RuntimeError('Run the driver from a shell with Node available')
    node = Path(installed).resolve()
    version = subprocess.check_output([node, '--version'], text=True).strip()
    home = out/'home'
    binary = home/'.nvm/versions/node'/version/'bin/node'
    binary.parent.mkdir(parents=True)
    env = {k: v for k, v in os.environ.items() if not k.startswith(('JUDAS_', 'NVM_', 'NODE_'))}
    env.update(HOME=str(home), PATH='/usr/bin:/bin', SDL_AUDIODRIVER='dummy')
    if shutil.which('node', path=env['PATH']):
        # Keep system tools but simulate a desktop session without a system node.
        tools = out/'path'
        tools.mkdir()
        for file in Path('/usr/bin').iterdir():
            if file.name not in ('node', 'nodejs') and file.is_file() and os.access(file, os.X_OK):
                (tools/file.name).symlink_to(file)
        env['PATH'] = str(tools)
    assert not shutil.which('node', path=env['PATH'])
    for key in ('CONFIG', 'DATA', 'CACHE', 'STATE'):
        env[f'XDG_{key}_HOME'] = str(out/key)

    def run(name, command, negative=False, **options):
        log = out/(name + '.log')
        with log.open('w') as stream:
            result = subprocess.run(command, env=dict(env, **options), cwd=out, timeout=150,
                                    stdout=stream, stderr=stream)
        text = log.read_text()
        if (result.returncode != 0) != negative or (not negative and ': FAIL' in text):
            raise AssertionError(f'{log}: {text[-900:]}')
        return text

    kit = sdk/'share/judas/editor-plugin/v1'
    plugin = out/'drop.so'
    run('compile', ['cc', '-shared', '-fPIC', '-I', kit/'include', kit/'examples/Drop.c', '-o', plugin])
    shutil.copytree(sdk/'projects/vehicle_v2_workshop', out/'game')
    project = out/'game/Vehicle_V2_Workshop.judasproj'
    scene = out/'game/Scenes/workshop.judas'
    before = scene.read_bytes()
    export = [sdk/'judas_export', '--native', project]
    failure = run('no-node', [*export, out/'missing'], negative=True)
    assert 'Node.js not found' in failure, failure[-700:]
    binary.symlink_to(node)
    backends = {'opengl': 'created OpenGL', 'vulkan': 'Vulkan backend:'}
    for api, marker in backends.items():
        prefix = out/api
        for suffix in ('0.play', '0.resident', '1.quit'):
            prefix.with_suffix('.' + suffix).touch()
        text = run(api, [sdk/'judas_editor', project], JUDAS_GRAPHICS=api,
                   XDG_CACHE_HOME=str(out/(api+'-cold-cache')),
                   JUDAS_EDITOR_AUTOTEST=str(prefix), JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1')
        for expected in (marker, '[native Play]', 'cycle 0 started', 'diagnostics=0',
                         'toolbar Stop activated: PASS', 'unchanged document without a live image: PASS'):
            assert expected in text, (api, expected)
        assert re.search(r'[1-9]\d* compiled', text), text[-700:]
        drop = run(api+'-drop', [sdk/'judas_editor', project], JUDAS_GRAPHICS=api,
                   JUDAS_EDITOR_AUTOTEST=str(out/(api+'-drop')), JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1',
                   JUDAS_EDITOR_PLUGIN=str(plugin), JUDAS_EDITOR_AUTOTEST_PLUGIN='drop')
        for expected in (marker, 'supported drop result: PASS', 'drop preserved authored document: PASS'):
            assert expected in drop, (api, expected)
        assert scene.read_bytes() == before
    run('export', [*export, out/'cooked'])
    moved = out/'relocated'
    (out/'cooked').rename(moved)
    (out/'game').rename(out/'source-away')
    plugin.rename(out/'plugin-away')
    binary.unlink()
    for api, marker in backends.items():
        route = out/(api+'.txt')
        route.write_text('FRAMES 151\nFRAME_SECONDS 0.016666667\nENTITY 100\nLOG_EVERY 30\n'
                         'AXIS vehicle_throttle 1 10 145\n')
        text = run(api+'-player', [moved/'judas'], JUDAS_GRAPHICS=api, JUDAS_TEST_SCRIPT=str(route))
        rows = [line.split(',') for line in text.splitlines() if re.match(r'^\d+,', line)]
        assert marker in text and len(rows) == 6, text[-600:]
        distance = math.dist(*[(float(r[2]), float(r[4])) for r in (rows[0], rows[-1])])
        assert math.isfinite(distance) and distance > 1, distance
        print(api, 'road car horizontal travel', distance)


if __name__ == '__main__':
    main(*(Path(arg).resolve() for arg in sys.argv[1:]))
