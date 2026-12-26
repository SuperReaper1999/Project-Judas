"""Exercise twelve residents through the native player and an isolated disk slot."""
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
parser.add_argument('--size', choices=('640x360', '1280x720', '1920x1080'), default='1280x720')
args = parser.parse_args()
player, project, out = (p.resolve() for p in (args.player, args.project, args.out))
out.mkdir(parents=True)


def run(name, frames, frame_seconds, commands):
    route = out/(name+'.route')
    route.write_text(f'FRAMES {frames}\nFRAME_SECONDS {frame_seconds}\nLOG_EVERY 5000\n'
                     + 'EXPECT_VIEWPORT '+args.size.replace('x',' ')+' 1\n'+commands)
    env = dict(os.environ, JUDAS_TEST_SCRIPT=str(route), JUDAS_GRAPHICS=args.graphics,
               JUDAS_WINDOW_SIZE=args.size, XDG_DATA_HOME=str(out/'data'),
               XDG_CONFIG_HOME=str(out/'config'), XDG_CACHE_HOME=str(out/'cache'),
               XDG_STATE_HOME=str(out/'state'), SDL_AUDIODRIVER='dummy')
    log = out/(name+'.log')
    with log.open('w') as stream, (out/(name+'.err')).open('w') as err:
        subprocess.run([player,project],env=env,stdout=stream,stderr=err,check=True,timeout=360)
    lines = log.read_text().splitlines() + (out/(name+'.err')).read_text().splitlines()
    marker = 'created Vulkan device' if args.graphics == 'vulkan' else 'created OpenGL'
    assert any(line.startswith('[Graphics] '+marker) for line in lines), (name, args.graphics)
    assert not any('script fault' in l.lower() for l in lines)
    samples = [json.loads(l[9:]) for l in lines if l.startswith('JS: MILL ')]
    assert samples
    return {s['tick']:s for s in samples}


def taps(frames):
    return ''.join(f'TAP F {f}\n' for f in frames)


def distance(a,b):
    return max(math.dist([p[k] for k in 'xyz'],[q[k] for k in 'xyz'])
               for p,q in zip(a,b,strict=True))


def towns_match(a,b):
    # Identical policy, synchronized local clocks.
    for key in ('town','agents','choices'):
        assert a[key] == b[key], key


frames = [20,60,99,115,140,220,250,300,400,500,510,518]
route = 'TAP A 10\n'+taps(frames)
scheduled = run('scheduled',521,'.05',route+'TAP K 100\nWAIT_SERVICES save 30000 101\n'
                +'TAP C 512\nSCREENSHOT 250 '+str(out/'home.png')+'\n')
detailed = run('detailed',521,'.05',route+'TAP C 0\n')
assert scheduled.keys() == detailed.keys() and len(scheduled) == len(frames)
samples = list(scheduled.values())
assert len(samples[0]['rows']) == 6
assert samples[3]['x'] == 144 and samples[-3]['x'] == 0
assert not samples[-2]['full'] and samples[-1]['full']
max_error = 0
for s in samples:
    d = detailed[s['tick']]
    assert s['x'] == d['x'] and d['full'] and not d['abstract']
    for i,(r,a) in enumerate(zip(s['rows'],d['rows'],strict=True)):
        lag = s['tick']-r['town']['vale']['tick']
        error = distance(r['pos'],a['pos'])
        assert 0 <= lag <= 2 and error <= lag*.101+.002, (s['tick'],i,lag,error)
        max_error = max(max_error,error)
        if not lag:
            towns_match(r,a)
        if r['near']:
            assert r['supported'] == [True,True]
for i,(r,a) in enumerate(zip(samples[-1]['rows'],list(detailed.values())[-1]['rows'],strict=True)):
    assert r['near'] and r['returns'] >= 1 and all(v > 0 for v in r['remote'])
    assert [p+q for p,q in zip(r['physical'],r['remote'])] == a['physical']
    assert len(r['town']['meals']) == 2 and all(l['receipt'] for l in r['town']['lots'])
    assert r['town']['plan']['goals'][0]['status'] == 'fulfilled'
    assert r['town']['book']['records'][0]['kind'] == 'traded'
    assert samples[0]['rows'][i]['near'] == samples[-2]['rows'][i]['near'] == (i%3 == 0)
    assert samples[3]['rows'][i]['near'] == (i%3 == 2)

slot, = (out/'data').rglob('mill.save')
saved = slot.read_bytes()
load = 'TAP L 3\nWAIT_SERVICES save 30000 5\n'
probe = run('load-clock',10,'.016666667',load+taps([7]))
offset = next(iter(probe))-7
assert offset > 250
# Inspect the separate process at exactly the same fixed ticks as the interrupted tour.
ticks = [s['tick'] for s in (samples[3],samples[5],samples[8],samples[-2])]
cold = run('cold',ticks[-1]-offset+3,'.016666667',load+taps([t-offset for t in ticks]))
assert cold.keys() == set(ticks) and slot.read_bytes() == saved
cold_error = 0
for t in ticks:
    s,c = scheduled[t],cold[t]
    for key in ('x','full','body','abstract','peak'):
        assert s[key] == c[key], (t,key)
    for r,a in zip(s['rows'],c['rows'],strict=True):
        towns_match(r,a)
        for key in ('near','returns','physical','remote','supported'):
            assert r[key] == a[key], (t,key)
        cold_error = max(cold_error,distance(r['pos'],a['pos']))
assert cold_error <= .002, cold_error
# Freeze only the visible western fields. The other four ledgers keep producing.
frost = list(run('field-control',185,'.05','TAP T 0\nTAP F 115\nTAP T 120\nTAP F 181\n').values())
for i,(before,after) in enumerate(zip(frost[0]['rows'],frost[1]['rows'],strict=True)):
    town = before['town']
    if i%3 == 0:
        assert town['frost'] and town['vale']['people'][0]['work'] == 0
        assert town['lots'][0]['receipt'] is None
        assert not after['town']['frost'] and after['town']['vale']['people'][0]['work'] > 0
    else:
        assert not town['frost'] and after['town']['lots'][0]['receipt'] is not None
last = samples[-1]
assert sum(r['town']['vale']['people'][0]['work'] for r in last['rows']) == 4320
assert sum(len(r['town']['meals']) + r['town']['vale']['people'][0]['meals'] for r in last['rows']) == 36
assert sum(len(r['town']['lots']) for r in last['rows']) == 12
report = dict(api=args.graphics,size=args.size,finalTick=last['tick'],coldTicks=ticks,policyMaxPositionError=max_error,
              coldMaxPositionError=cold_error,scheduledPairSteps=samples[-2]['abstract'],
              detailedPairSteps=samples[-2]['body'],peakPairSteps=last['peak'],
              residents=[dict(receipts=[l['receipt'] for l in r['town']['lots']],
                              meals=r['town']['meals'],grower=r['town']['vale']['people'][0],
                              physical=r['physical'],remote=r['remote'],returns=r['returns'])
                         for r in last['rows']])
(out/'functional.json').write_text(json.dumps(report,indent=2)+'\n')
print('Twelve residents, tour, movement parity, ledgers, native decisions and cold continuation passed.')
