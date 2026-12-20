"""Validate the live transition from an uncontrolled landing in the stock player."""
import json
from pathlib import Path
import sys
import numpy as np

root = Path(sys.argv[1])
summary = {}
for case in ('chest', 'side', 'forward', 'backward'):
    lines = (root/case/'log').read_text().splitlines()

    def rows(key):
        prefix = 'JS: '+key+' '
        return [s[len(prefix):] for s in lines if s.startswith(prefix)]

    def samples(key):
        return np.array([json.loads(s) for s in rows(key)])

    fall = samples('fall')
    assert rows('hit') == ['20'] and fall[0,2] > .9 and fall[-1,2] < .35
    assert np.all(np.diff(fall[:,0]) == 1)
    assert np.all(fall[-18:,5] > 4) and np.all(fall[-18:,6:] < [.12,.45])
    facing = float(fall[-1,4])
    result = summary[case] = dict(settled_tick=int(fall[-1,0]), facing=facing,
                                 load_N=float(60*fall[-18:,5].mean()))
    if case in ('chest', 'side'):
        assert rows('unsafe') and not rows('selected') and not rows('motor')
        snapshot, = rows('retired')
        result['result'] = 'remain passive'
    else:
        assert abs(facing) > .75 and rows('selected') == ['BackRise' if facing > 0 else 'Rise']
        pivot = samples('pivot')
        displacement = np.linalg.norm(np.diff(np.vstack((fall[-1,1:4],pivot[:,1:])),axis=0),axis=1)
        assert displacement[0] < .015 and displacement.max() < .06
        result.update(clip=rows('selected')[0], activation_step_m=float(displacement[0]))
        rise = samples('rise')
        if case == 'backward':
            assert facing > 0 and not rows('release')
            palms = 60*rise[119:150,5:7].mean(axis=0)
            soles = 60*rise[224:250,7:9].mean(axis=0)
            assert min(palms)>60 and min(soles)>100 and np.all(rise[-24:,7:9]>0)
            motor = samples('motor')
            t = int(motor[0,0])
            walk = float(motor[22,3]-motor[-1,3])
            assert motor[2:,4].all() and walk>.9 and displacement[t-1]<.001
            result.update(result='walk', palms_N=palms.tolist(), soles_N=soles.tolist(),
                          handover_m=float(displacement[t-1]), walk_m=walk)
            continue
        assert facing < 0 and not rows('motor') and not rows('blocked')
        t = int(rows('release')[0])
        press = rise[t-8:t,5:7]
        assert np.all(press.sum(axis=1)>3) and np.all(press.min(axis=1)<.25*press.sum(axis=1))
        assert max(pivot[-60:,2])<.3
        snapshot, = rows('afterRelease')
        result.update(result='unbalanced press', release_tick=t)
    state = json.loads(snapshot)
    assert state['mode']=='passive' and state['drives'] and all(d['torque']==0 for d in state['drives'])
(root/'falls.json').write_text(json.dumps(summary,indent=2)+'\n')
print(summary)
