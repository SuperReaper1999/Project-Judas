"""Guarded opt-in Linux SDK export → patch → player and save regression."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT/'tools'))
import game_patch


def main(sdk, out):
    out.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.startswith('JUDAS_')}
    env.update(XDG_DATA_HOME=str(out/'data'), XDG_CACHE_HOME=str(out/'cache'),
               XDG_CONFIG_HOME=str(out/'config'), SDL_AUDIODRIVER='dummy')

    def run(label, cmd, *, rejected=False, **flags):
        log = out/(label+'.log')
        with log.open('w') as stream:
            result = subprocess.run(cmd, cwd=out, env=dict(env, **flags), timeout=180,
                                    stdout=stream, stderr=subprocess.STDOUT)
        text = log.read_text()
        if rejected:
            assert result.returncode > 0 and 'Content fingerprint changed' in text, log
            assert 'Load refused before world replacement' in text, log
        else:
            assert result.returncode == 0, log
        return text

    project = out/'lab'
    shutil.copytree(ROOT/'projects/browser_player_lab', project, ignore=shutil.ignore_patterns('Saves'))
    export = [sdk/'judas_export', project/'Browser_Player_Lab.judasproj']
    a, b, delta, staged = (out/key for key in ('A', 'B', 'patch', 'staged'))
    notice = project/'Assets/LICENSE.txt'
    notice.write_text('Fixture A')
    run('first', export+[a])
    notice.rename(project/'Assets/LICENSE.md')
    (project/'Assets/LICENSE.md').write_text('Fixture B')
    scene = project/'Scenes/main.judas'
    scene.write_text('\n'.join('  background-color 0.2 0.3 0.4' if line.startswith('  background-color ')
                               else line for line in scene.read_text().splitlines())+'\n')
    run('second', export+[b])
    before = game_patch.package(a)
    tool = [sys.executable, '-I', '-B', sdk/'tools/game_patch.py']
    receipt = json.loads(run('create', tool+['create', a, b, delta]))
    assert 'Assets/LICENSE.txt' in receipt['removed'] and 'Assets/LICENSE.md' in receipt['added']
    assert 'Scenes/main.judas' in receipt['changed']
    assert json.loads(run('stage', tool+['stage', a, delta, staged, '--sha256', receipt['patch']])) == receipt
    assert game_patch.package(staged) == game_patch.package(b)
    prepared = out/'editor-patch'
    report = run('prepare', tool+['prepare', '--', project/'Browser_Player_Lab.judasproj',
                                  a, prepared, sdk/'judas_export'])
    assert receipt['patch'] in report and '1 added' in report and '1 removed' in report, report
    assert game_patch.inventory(prepared) == game_patch.inventory(delta)
    assert not list(out.glob('.judas-patch-export-*'))
    print(receipt, flush=True)

    def play(label, root, api, action='', rejected=False):
        route = out/(label+'.route')
        image = out/(label+'.png')
        route.write_text('FRAMES 120\nFRAME_SECONDS 0.016666667\n' + action +
                         f'SCREENSHOT 90 {image}\n')
        text = run(label, [root/'judas'], JUDAS_TEST_SCRIPT=str(route), JUDAS_GRAPHICS=api,
                   rejected=rejected)
        if not rejected:
            assert image.is_file() and '\n119,' in text and 'PLAYER_PROBE' in text, label
        return text

    save = play('save', a, 'opengl', 'ACTION save_game 1 20 23\n')
    assert '"operation":"save","slot":"player","state":"completed"' in save
    slot, = (out/'data').rglob('player.save')
    old = hashlib.sha256(slot.read_bytes()).digest()
    load = 'ACTION load_game 1 20 23\n'
    assert '"restored":true' in play('reload', a, 'opengl', load)
    play('refused', staged, 'vulkan', load, rejected=True)
    for api in ('opengl', 'vulkan'):
        log = play(api, staged, api, 'HOLD W 5 80\n')
        last = next(line for line in log.splitlines() if line.startswith('119,'))
        assert float(last.split(',')[4]) < 2.0, 'player did not advance'
        assert ('Vulkan backend:' if api == 'vulkan' else 'API=OpenGL') in log
    assert hashlib.sha256(slot.read_bytes()).digest() == old
    assert game_patch.package(a) == before and game_patch.package(staged) == game_patch.package(b)
    print('PASS full export equivalence, both players, strict save rejection and original slot integrity')


if __name__ == '__main__':
    main(*(Path(arg).resolve() for arg in sys.argv[1:]))
