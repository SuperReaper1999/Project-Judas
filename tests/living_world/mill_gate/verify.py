"""Qualify the published gate transition, motor collision and disk continuation."""
import argparse
import json
import math
import os
from pathlib import Path
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
for name in ('player', 'project', 'out'):
    parser.add_argument(name, type=Path)
parser.add_argument('--graphics', choices=('opengl', 'vulkan'), default=os.getenv('JUDAS_GRAPHICS', 'opengl'))
parser.add_argument('--size', choices=('640x360', '1280x720', '1920x1080'),
                    default=os.getenv('JUDAS_WINDOW_SIZE', '1280x720'))
args = parser.parse_args()
player, project, out = (p.resolve() for p in (args.player, args.project, args.out))
out.mkdir(parents=True)
lane = 2


def inspect_points(ticks):
    return ''.join(f'TAP F {t}\n' for t in ticks)


def play(label, frames, commands):
    route = out/(label+'.route')
    route.write_text(f'FRAMES {frames}\nFRAME_SECONDS 0.016666667\nLOG_EVERY 2000\n'
                     + 'EXPECT_VIEWPORT '+args.size.replace('x',' ')+' 1\n'+commands)
    env = dict(os.environ, JUDAS_TEST_SCRIPT=str(route), JUDAS_GRAPHICS=args.graphics,
               JUDAS_WINDOW_SIZE=args.size, XDG_DATA_HOME=str(out/'data'),
               XDG_CONFIG_HOME=str(out/'config'), XDG_CACHE_HOME=str(out/'cache'),
               XDG_STATE_HOME=str(out/'state'), SDL_AUDIODRIVER='dummy')
    path = out/(label+'.log')
    error = out/(label+'.err')
    with path.open('w') as log, error.open('w') as err:
        subprocess.run([player,project],env=env,stdout=log,stderr=err,check=True,timeout=300)
    logs = path.read_text()
    diagnostics = logs + '\n' + error.read_text()
    marker = 'created Vulkan device' if args.graphics == 'vulkan' else 'created OpenGL'
    assert any(line.startswith('[Graphics] '+marker) for line in diagnostics.splitlines()), (label, args.graphics)
    for fault in ('script fault','script exception','typeerror:','referenceerror:'):
        assert fault not in diagnostics.lower(), (label,fault)
    def reports(prefix):
        return {v['tick']:v for l in logs.splitlines() if l.startswith(prefix)
                for v in [json.loads(l[len(prefix):])]}
    rows, gates = reports('JS: MILL '), reports('JS: FIELD_GATE ')
    assert rows and rows.keys() == gates.keys()
    return {t:(snapshot,gates[t]) for t,snapshot in rows.items()}


def gap(a,b):
    return max(math.dist([p[k] for k in 'xyz'], [q[k] for k in 'xyz'])
               for p,q in zip(a,b,strict=True))


ticks = [18,24,42,75,99,117,123,150,237,360,450,1080]
tap = inspect_points(ticks)
commands = 'TAP D 20\nTAP D 120\n'
closed = play('scheduled',1083,commands+tap+'TAP K 80\nWAIT_SERVICES save 30000 81\n')
detailed = play('detailed',1083,'TAP C 0\n'+commands+tap)
opened = play('open-control',1083,tap)
assert set(closed) == set(detailed) == set(opened) == set(ticks)
max_error = 0
for t in ticks:
    (s,g),(d,dg),(o,og) = closed[t],detailed[t],opened[t]
    r,a = s['rows'][lane],d['rows'][lane]
    assert s['x'] == d['x'] == o['x'] == 0 and not s['full'] and d['full']
    assert g == dg and g['closed'] == (24 <= t <= 117)
    assert g['collider'] == ('8000' if g['closed'] else None) and og['collider'] is None
    for i,unaffected in enumerate(o['rows']):
        if i != lane:
            assert unaffected == s['rows'][i], (t,i,'unrelated lane changed')
    assert r['town']['vale']['tick'] == a['town']['vale']['tick'] == t
    for key in ('town','choices','agents'):
        assert r[key] == a[key], (t,key)
    max_error = max(max_error,gap(r['pos'],a['pos']))
    if g['closed']:
        assert r['near'] and r['supported'] == [True,True]
        assert r['remote'] == closed[24][0]['rows'][lane]['remote']
        assert r['choices'][0]['target'] == '2103' and r['choices'][0]['action'] == 'grow'
        assert r['town']['vale']['people'][0]['work'] == 0
        assert all(lot['receipt'] is None for lot in r['town']['lots'])
assert max_error < .002, max_error
def row(run,t):
    return run[t][0]['rows'][lane]
assert not row(closed,18)['near'] and row(closed,18)['remote'][0] > 0
contact = row(closed,42)['pos'][0]['z']
assert -4.60 < contact < -4.55 and abs(row(closed,117)['pos'][0]['z']-contact) < .002
assert row(closed,117)['physical'][0] > row(closed,42)['physical'][0]
assert row(opened,117)['town']['vale']['people'][0]['work'] > 0
assert not row(closed,150)['near'] and row(closed,150)['pos'][0]['z'] < -6
assert row(closed,237)['town']['vale']['people'][0]['work'] > 0
# The interruption is long enough to break the first promise in both simulations.
delayed = row(closed,1080)['town']
assert delayed['plan']['goals'][0]['status'] == 'expired' and delayed['book']['records'][0]['kind'] == 'missed'
assert all(lot['receipt'] is None for lot in delayed['lots'])
assert all(lot['receipt'] for lot in row(opened,1080)['town']['lots'])

# This request reaches the normal publication slot with the capsule inside the gate footprint.
refusal = play('occupied',155,'TAP D 36\n'+inspect_points([39,150]))
assert set(refusal) == {39,150}
for t,(s,g) in refusal.items():
    assert not g['closed'] and g['collider'] is None and g['notice']
    assert not s['rows'][lane]['near']
assert refusal[150][0] == opened[150][0]

slot, = (out/'data').rglob('mill.save')
original = slot.read_bytes()
load = 'TAP L 3\nWAIT_SERVICES save 30000 5\n'
probe = play('load-clock',10,load+inspect_points([7]))
first, = probe
assert probe[first][1]['closed'] and probe[first][1]['collider'] == '8000'
offset = first-7
checkpoints = [99,117,123,237,450,1080]
cold = play('cold',1083-offset,load+f'TAP D {120-offset}\n'+inspect_points([t-offset for t in checkpoints]))
assert set(cold) == set(checkpoints) and slot.read_bytes() == original
cold_error = 0
for t in checkpoints:
    (s,g),(c,cg) = closed[t],cold[t]
    assert g == cg
    for key in ('tick','x','full','body','abstract','peak'):
        assert s[key] == c[key], (t,key)
    for r,a in zip(s['rows'],c['rows'],strict=True):
        for key in ('near','returns','remote','physical','supported','town','agents','choices'):
            assert r[key] == a[key], (t,key)
        cold_error = max(cold_error,gap(r['pos'],a['pos']))
assert cold_error < .002, cold_error
result = dict(api=args.graphics,size=args.size,contactZ=contact,controlMaxPositionError=max_error,coldMaxPositionError=cold_error,
              coldTicks=checkpoints,closedRemoteMoveCounts=row(closed,117)['remote'],
              openControlWorkAt117=row(opened,117)['town']['vale']['people'][0]['work'],
              workAfterReopen=row(closed,237)['town']['vale']['people'][0]['work'],
              receipts=[r['receipt'] for r in row(closed,1080)['town']['lots']])
(out/'gate.json').write_text(json.dumps(result,indent=2)+'\n')
print('Gate collision, distant promotion, occupied refusal, unrelated lanes and cold continuation passed.')
