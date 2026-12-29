"""Drive the ordinary player through a courier trip, a disk load and a closed control."""
import argparse
import json
import os
from pathlib import Path
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
for name in ('player', 'project', 'out'):
    parser.add_argument(name, type=Path)
parser.add_argument('--graphics', choices=('opengl', 'vulkan'), default='opengl')
parser.add_argument('--size', choices=('1280x720', '1920x1080'), default='1280x720')
args = parser.parse_args()
out = args.out.resolve()
out.mkdir(parents=True)


def play(label, commands):
    route = out/(label+'.route')
    route.write_text('FRAMES 165\nFRAME_SECONDS 0.016666667\nLOG_EVERY 2000\n'
                     + 'EXPECT_VIEWPORT '+args.size.replace('x', ' ')+' 1\n'+commands)
    env = dict(os.environ, JUDAS_TEST_SCRIPT=str(route), JUDAS_GRAPHICS=args.graphics,
               JUDAS_WINDOW_SIZE=args.size, XDG_DATA_HOME=str(out/'data'),
               XDG_CONFIG_HOME=str(out/'config'), XDG_CACHE_HOME=str(out/'cache'),
               XDG_STATE_HOME=str(out/'state'), SDL_AUDIODRIVER='dummy')
    log = out/(label+'.log')
    with log.open('w') as stream:
        subprocess.run([args.player.resolve(), args.project.resolve()], env=env, stdout=stream,
                       stderr=subprocess.STDOUT, check=True, timeout=300)
    text = log.read_text()
    marker = 'created Vulkan device' if args.graphics == 'vulkan' else 'created OpenGL'
    assert '[Graphics] '+marker in text
    for fault in ('script fault', 'script exception', 'typeerror:', 'referenceerror:'):
        assert fault not in text.lower(), (label, fault)
    if label == 'cold':
        # Service completion can vary by a fixed step. Require exactly one
        # restore from the parked interval after the request and before tick 48.
        restored, = [int(line.split()[-1]) for line in text.splitlines()
                     if line.startswith('JS: SHOP_RESTORE ')]
        assert 40 <= restored < 48
    rows = [json.loads(line.removeprefix('JS: SHOP ')) for line in text.splitlines()
            if line.startswith('JS: SHOP ')]
    assert all(r['bread']+r['sold'] == 1 and r['near'] != r['stopped'] for r in rows)
    return {r['tick']: r for r in rows}


trip = play('trip', 'TAP K 40\nWAIT_SERVICES save 30000 41\n')
slot, = (out/'data').rglob('shop.save')
saved = slot.read_bytes()
cold = play('cold', 'TAP L 3\nWAIT_SERVICES save 30000 5\n')
closed = play('closed', 'TAP C 2\n')
assert saved and saved == slot.read_bytes()
for run in (trip, closed):
    assert run[8]['status'] == 'complete' and -7 < run[8]['x'] < -5
    assert run[25]['status'] == 'partial' and run[25]['x'] < -4
    assert run[39]['stopped'] and run[39]['revision'] == run[25]['revision']
for run in (trip, cold, closed):
    assert run[48]['stopped'] and not run[60]['stopped']
    for t in (48, 60, 65):
        assert abs(run[t]['x']-trip[25]['x']) < .002 and run[t]['sold'] == 0
    assert run[65]['status'] == 'partial' and run[65]['gateZ'] == -5
for run in (trip, cold):
    assert run[80]['gateZ'] == 3 and run[80]['status'] == 'complete'
    assert run[80]['revision'] > run[65]['revision'] and run[80]['x'] > run[65]['x']
    for t in (150, 160):
        assert run[t]['sold'] == 1 and abs(run[t]['x']) < .22 and abs(run[t]['z']+5) < .22
for t in (80, 150, 160):
    assert closed[t]['status'] == 'partial' and closed[t]['sold'] == 0
    assert abs(closed[t]['x']-closed[25]['x']) < .002
    assert abs(trip[t]['x']-cold[t]['x']) < .002
print(args.graphics, args.size, 'shop route passed', trip[25]['x'], trip[160]['x'])
