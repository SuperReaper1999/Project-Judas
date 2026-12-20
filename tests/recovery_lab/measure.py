"""Check fixed-tick observations from the actual player, not clip completion."""
from pathlib import Path
import json
import sys
import numpy as np

root = Path(sys.argv[1])
results = {}
for name in ('normal', 'moderate', 'weak'):
    lines = (root / name / 'log').read_text().splitlines()

    def rows(label):
        prefix = 'JS: ' + label + ' '
        return [json.loads(line[len(prefix):]) for line in lines if line.startswith(prefix)]

    rise = np.array(rows('rise'))
    pivot = np.array(rows('pivot'))
    motor = np.array(rows('motor'))
    assert rows('effort') == ([1] if name == 'normal' else [.5] if name == 'moderate' else [.08])
    assert np.array_equal(pivot[:, 0], np.arange(1, 452))
    assert np.isfinite(rise).all() and np.isfinite(pivot).all()
    travel = np.linalg.norm(np.diff(pivot[:, 1:], axis=0), axis=1)
    result = results[name] = {
        'press_N_per_palm_ticks_51_65': (60 * rise[50:65, 5:7].mean(axis=0)).tolist(),
        'max_pivot_step_m': float(travel.max()),
        'max_pivot_height_m': float(pivot[:, 2].max()),
    }
    if name != 'weak':
        # Average over a contact window so one impulse spike cannot qualify.
        palms = rise[:, 5:7].sum(axis=1)
        feet = rise[:, 7:9].sum(axis=1)
        assert palms[50:65].mean() > feet[50:65].mean()
        assert feet[199:220].mean() * 60 > 500 and not palms[199:220].any()
        result.update(last_palm_tick=int(rise[palms > 0, 0][-1]),
                      feet_N_ticks_200_220=float(feet[199:220].mean() * 60),
                      hip_dip_m=float(rise[129:160, 2].max() - rise[160:200, 2].min()))
        # The first 30 ticks include contact settling at the held prone pose.
        assert max(pivot[9:30, 2]) < .15
        assert min(rise[9:30, 5:7].mean(axis=0)) > .1
        assert min(result['press_N_per_palm_ticks_51_65']) > 100
        assert len(motor) >= 60 and not rows('release')
        assert np.all(rise[-24:, 7:9] > 0) and np.all(rise[-24:, 4] > .985)
        assert np.all(motor[2:, 4]) and motor[0, 3] - motor[-1, 3] > .6
        t = int(motor[0, 0])
        result.update(first_motor_tick=t, handover_step_m=float(travel[t-2]),
                      supported_walk_m=float(motor[22, 3] - motor[-1, 3]),
                      prone_load_N_per_palm=(rise[9:30, 5:7].mean(axis=0)*60).tolist())
    else:
        after, = rows('afterRelease')
        assert not len(motor) and after['mode'] == 'passive'
        assert after['drives'] and all(d['torque'] == 0 for d in after['drives'])
        assert max(pivot[-60:, 2]) < .3
        result.update(released_tick=rows('release')[0])
    assert travel.max() < .06, result
print(json.dumps(results, indent=2))
(root / 'measurements.json').write_text(json.dumps(results, indent=2)+'\n')
