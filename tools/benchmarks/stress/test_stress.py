"""CPU-only checks of the workload design and timing joins."""
import unittest

from interior import depot
from report import check_scene, distribution, gpu_times, shadow_mix


def snapshot(tag, pending=False, submitted=150):
    return dict(frame_id=tag, passes=[dict(name='Whole runtime frame', pending=pending,
                                          gpu_start_ns=100, gpu_end_ns=200, ms=1.75,
                                          submitted_cpu_ns=submitted)])


class StressTest(unittest.TestCase):
    def test_gpu_lag_and_missing(self):
        rows = [dict(frame_id=i, cpu_start_ns=100, cpu_end_ns=200) for i in range(120,125)]
        samples = [snapshot(i) for i in range(113,120)]
        samples.extend([snapshot(120),snapshot(121,True),snapshot(123,submitted=201),snapshot(124)])
        self.assertEqual(gpu_times(rows, samples), [1.75,None,None,None,1.75])
        with self.assertRaisesRegex(ValueError, 'duplicate'):
            gpu_times(rows, samples+[snapshot(120)])

    def test_shadow_source_count_is_not_chart_count(self):
        frame = dict(observed=dict(aux=0, budget=4, points=6, spots=6, sun=3,
                                   redrawn=13, reused=4),
                     counters={'Shadow sources requested':12, 'Shadow sources selected':4})
        self.assertEqual(shadow_mix(frame), (6,6,2,2))
        for key in ['redrawn', 'aux', 'points']:
            frame['observed'][key] += 1
            with self.assertRaises(ValueError):
                shadow_mix(frame)
            frame['observed'][key] -= 1

    def test_same_shell(self):
        geometry = []
        for lamps in (False,True):
            for physics in (False,True):
                scene = depot('control',1,False,lamps,physics)['data']
                items = [o['fields'] for o in scene['objects']]
                self.assertEqual(sum('light' in f for f in items),4 if lamps else 0)
                self.assertEqual(sum(f.get('body',{}).get('motion',{}).get('symbol')=='dynamic'
                                     for f in items),96 if physics else 0)
                geometry.append([{k:v for k,v in f.items() if k!='body'} for f in items if 'render' in f])
        self.assertEqual(len(geometry[0]),577)
        self.assertTrue(all(g==geometry[0] for g in geometry))

    def test_direct_light_control(self):
        def fields(shadows):
            return [o['fields'] for o in depot('control',1,False,True,False,shadows)['data']['objects']]
        a,b = fields(True),fields(False)
        lights = [f for f in a if 'light' in f]
        self.assertEqual(len(lights),4)
        for f in lights:
            self.assertTrue(f['light.shadows'])
            f['light.shadows'] = False
        self.assertEqual(a,b)

    def test_effective_work(self):
        with self.assertRaisesRegex(ValueError, 'loose cargo'):
            check_scene('active-512', [dict(track=[x,0,0],dynamic=640,awake=128,contacts=5)
                                       for x in (0,1)], '', True)
        with self.assertRaisesRegex(ValueError, 'camera missed'):
            check_scene('hall-heavy', [dict(eye=[0,0,z]) for z in (15,10,8)], '', True)
        with self.assertRaisesRegex(ValueError, 'actors or particles'):
            check_scene('combined', [dict(gpu_particles=1,grids=1)],
                        'JS: WHOLE_ENGINE_TERRAIN {"ready":true,"busy":false}\n'+
                        'JS: WHOLE_ENGINE_COMBINED {"actors":32,"supported":32,"live":0,"backend":"gpu"}\n'*3,
                        True)

    def test_distribution_preserves_outlier(self):
        result = distribution([1]*179+[300])
        self.assertEqual(result['p99'],1)
        self.assertEqual(result['maximum'],300)


if __name__ == '__main__':
    unittest.main()
