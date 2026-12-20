"""Check loaded contacts, clearance failure and motor takeover in player logs."""
import json
from pathlib import Path
import sys
import numpy as np

directory = Path(sys.argv[1]) / sys.argv[2]
lines = (directory/'log').read_text().splitlines()

def read(key):
    prefix = 'JS: '+key+' '
    return [json.loads(s[len(prefix):]) for s in lines if s.startswith(prefix)]

pivot = np.array(read('pivot'))
rise = np.array(read('rise'))
travel = np.linalg.norm(np.diff(pivot[:,1:],axis=0),axis=1)
assert np.array_equal(pivot[:,0], np.arange(1,452))
assert read('effort') == [1] and travel.max() < .06
head = [row[-1]['y'] for row in read('support')]
results = dict(max_step_m=float(travel.max()), max_head_centre_m=max(head))
if directory.name == 'blocked':
    assert read('supine') == [False] and read('blocked') == [2]
    assert read('release') == [75] and not read('motor')
    state, = read('afterRelease')
    assert state['mode']=='passive' and state['drives']
    assert all(d['torque']==0 for d in state['drives'])
    assert max(head)+.2 < 1.16 and max(pivot[-60:,2]) < .2
    results.update(release_tick=75, ceiling_m=1.16)
else:
    assert read('supine') == [True] and not read('blocked') and not read('release')
    motor = np.array(read('motor'))
    t = int(motor[0,0])
    palms = 60*rise[119:150,5:7].mean(axis=0)
    feet = 60*rise[224:250,7:9].mean(axis=0)
    assert min(palms)>60 and min(feet)>100 and not rise[224:250,5:7].any()
    assert (rise[-24:,7:9]>0).all() and (rise[-24:,4]>.985).all()
    assert travel[t-2]<.001 and motor[2:,4].all()
    distance = float(motor[22,3]-motor[-1,3])
    assert distance>.9
    results.update(palms_N_120_150=palms.tolist(), feet_N_225_250=feet.tolist(),
                   motor_tick=t, handover_m=float(travel[t-2]), walk_m=distance)
print(results)
(directory/'results.json').write_text(json.dumps(results,indent=2)+'\n')
