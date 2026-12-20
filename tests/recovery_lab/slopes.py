"""Compare contact, support drift and motor handover in the four player captures."""
import json
from pathlib import Path
import sys
import numpy as np

root = Path(sys.argv[1])
results = {}
for name, downhill in [('normal', [0,0,0]), ('uphill', [0,0,1]), ('downhill', [0,0,-1]), ('across', [-1,0,0])]:
    lines = (root/name/'log').read_text().splitlines()
    def read(key):
        prefix = 'JS: '+key+' '
        return [json.loads(s[len(prefix):]) for s in lines if s.startswith(prefix)]
    rise = np.array(read('rise'))
    motor = np.array(read('motor'))
    pivot = np.array(read('pivot'))[:,1:]
    bodies = np.array([[[p[k] for k in 'xyz'] for p in row[1:]] for row in read('support')])
    assert np.array_equal(np.array(read('pivot'))[:,0], np.arange(1,452))
    assert read('effort') == [1] and np.isfinite(bodies).all()
    if name == 'across':
        assert bodies[0,1,1] - bodies[0,0,1] > .024
    def span(points):
        return float(np.max(np.linalg.norm(points[:,[0,2]]-points[0,[0,2]],axis=1)))
    feet = bodies[219:,:2].mean(axis=1)
    result = dict(press_N=(rise[50:65,5:7].mean(axis=0)*60).round(1).tolist(),
                  feet_N=(rise[199:220,7:9].mean(axis=0)*60).round(1).tolist(),
                  head_y=float(bodies[0,4,1]), foot_drift_m=span(feet),
                  individual_sole_m=[span(bodies[219:,i]) for i in (0,1)],
                  downhill_m=float((feet[-1]-feet[0])@downhill),
                  palm_drift_m=[span(bodies[50:80,i]) for i in (2,3)],
                  max_step_m=float(np.linalg.norm(np.diff(pivot,axis=0),axis=1).max()),
                  release=read('release'))
    if len(motor):
        assert np.all(rise[-24:,7:9] > 0) and np.all(rise[-24:,4] > .985)
        assert np.all(rise[199:220,5:7] == 0)
        t=int(motor[0,0])
        result.update(motor_tick=t, handover_m=float(np.linalg.norm(pivot[t-1]-pivot[t-2])),
                      idle_m=span(motor[:22,1:4]), supported=bool(motor[2:,4].all()),
                      walk_m=float(motor[22,3]-motor[-1,3]))
    results[name]=result
    print(name, result)
(root/'slopes.json').write_text(json.dumps(results,indent=2)+'\n')

# Require a real incline, substantial bilateral contact, and an uninterrupted
# transfer to ordinary locomotion. Track horizontal motion separately from
# vertical settling. Body centres can move when a planted sole rolls.
assert results['uphill']['head_y'] > results['normal']['head_y'] + .06
assert results['downhill']['head_y'] < results['normal']['head_y'] - .06
for name, r in results.items():
    assert not r['release'] and r.get('supported') and r['walk_m'] > .9, name
    assert min(r['press_N']) > 100 and min(r['feet_N']) > 150, name
    assert r['handover_m'] < .001 and r['max_step_m'] < .04, name
    assert max(r["individual_sole_m"]) < .04 and max(r["palm_drift_m"]) < .04, name
    assert r['foot_drift_m'] < .03 and r['idle_m'] < .01, name
