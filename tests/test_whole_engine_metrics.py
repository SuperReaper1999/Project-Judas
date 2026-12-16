import math
from pathlib import Path
import sys
import unittest
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools' / 'benchmarks'))
from performance.metrics import percentile, summarize, simulation_loss
from performance.timeline import merge_intervals, clock_mapping, frame_completion
from performance.comparison import compare
import copy
import json
import tempfile
from run_matrix import freeze_binary, verify_state


class WholeFrameMetricsTests(unittest.TestCase):
    def test_frozen_benchmarks_keep_separate_native_play_compilers(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            helper = Path('share/judas/compiler/scripts/native_play.mjs')
            for mode, prefix in [('baseline', Path('.')), ('candidate', Path('bin'))]:
                source = root / 'source' / mode
                (source / prefix).mkdir(parents=True)
                (source / helper).parent.mkdir(parents=True)
                (source / helper).write_text(mode)
                binary = source / prefix / 'benchmark'
                binary.write_text(mode)
                output = root / 'matrix' / mode
                self.assertEqual(freeze_binary(binary, output), output / prefix / binary.name)
                (source / helper).write_text('changed')
                binary.write_text('changed')
            for mode in ('baseline', 'candidate'):
                output = root / 'matrix' / mode
                self.assertEqual((output / helper).read_text(), mode)
                self.assertEqual(next(output.rglob('benchmark')).read_text(), mode)

    def test_explicit_lean_clock_records_keep_profiler_off_loss_visible(self):
        rows = [dict(discarded_seconds=.1, incoming_delta_clipped_seconds=.75,
                     cap_reached=True, steps=8, accumulator_seconds=0,
                     pending_simulation_seconds=.233333)]
        self.assertIsNone(simulation_loss(rows, profiled=False)['total_simulation_time_lost_seconds'])
        actual = simulation_loss(rows, profiled=False, clock_telemetry=True)
        self.assertAlmostEqual(actual['total_simulation_time_lost_seconds'], .85)
        self.assertEqual(actual['physics_cap_frames'], 1)
        self.assertEqual(actual['maximum_fixed_steps_per_frame'], 8)
        del rows[0]['discarded_seconds']
        self.assertIsNone(simulation_loss(rows, profiled=False, clock_telemetry=True)
                          ['total_simulation_time_lost_seconds'])

    def test_pending_time_is_distinct_from_discarded_time(self):
        rows = [dict(discarded_seconds=0, cap_reached=False,
                     incoming_delta_clipped_seconds=0, steps=3,
                     pending_simulation_seconds=.055, accumulator_seconds=.005),
                dict(discarded_seconds=0, cap_reached=False,
                     incoming_delta_clipped_seconds=0, steps=6,
                     pending_simulation_seconds=.104, accumulator_seconds=.004)]
        result = simulation_loss(rows)
        self.assertEqual(result['peak_pending_simulation_seconds'], .104)
        self.assertEqual(result['peak_post_step_accumulator_seconds'], .005)
        self.assertEqual(result['maximum_fixed_steps_per_frame'], 6)
        self.assertEqual(result['total_simulation_time_lost_seconds'], 0)
        del rows[0]['pending_simulation_seconds']
        self.assertIsNone(simulation_loss(rows)['peak_pending_simulation_seconds'])
        self.assertIsNone(simulation_loss(rows, profiled=False)['maximum_fixed_steps_per_frame'])

    def test_clock_loss_includes_both_discard_policies(self):
        rows = [{'discarded_seconds': .02, 'cap_reached': True,
                 'incoming_delta_clipped_seconds': .3},
                {'discarded_seconds': 0, 'cap_reached': False,
                 'incoming_delta_clipped_seconds': 0}]
        result = simulation_loss(rows)
        self.assertAlmostEqual(result['total_simulation_time_lost_seconds'], .32)
        self.assertEqual(result['physics_cap_frames'], 1)
        self.assertEqual(simulation_loss(rows, profiled=False)['total_simulation_time_lost_seconds'], None)

    def test_historical_or_partial_clock_capture_cannot_claim_zero_loss(self):
        rows = [{'discarded_seconds': .02, 'cap_reached': True}]
        self.assertEqual(simulation_loss(rows)['physics_discarded_seconds'], .02)
        self.assertIsNone(simulation_loss(rows)['total_simulation_time_lost_seconds'])
        rows += [{'discarded_seconds': 0, 'cap_reached': False,
                  'incoming_delta_clipped_seconds': 0}]
        self.assertIsNone(simulation_loss(rows)['total_simulation_time_lost_seconds'])

    def test_workload_state_rejects_static_or_incomplete_content(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder)
            (root/'invocation.json').write_text(json.dumps({'graphics_policy':'auto'}))
            log=root/'application.log'
            state=dict(revision=1,volumeChunks=0,remaining=0,ready=True,busy=False)
            log.write_text('JS: WHOLE_ENGINE_TERRAIN '+json.dumps(state))
            with self.assertRaises(RuntimeError):verify_state(root,'terrain-excavation')
            state.update(revision=20,volumeChunks=8,remaining=1)
            log.write_text('JS: WHOLE_ENGINE_TERRAIN '+json.dumps(state))
            with self.assertRaises(RuntimeError):verify_state(root,'terrain-excavation')
            state['remaining']=0
            log.write_text('JS: WHOLE_ENGINE_TERRAIN '+json.dumps(state))
            verify_state(root,'terrain-excavation')
            self.assertTrue(json.loads((root/'WORKLOAD_STATE.json').read_text())['passed'])
            combined=dict(actors=31,live=5000,backend='gpu',contacts=42,supported=32,minY=3,maxY=3)
            log.write_text('JS: WHOLE_ENGINE_COMBINED '+json.dumps(combined))
            with self.assertRaises(RuntimeError):verify_state(root,'combined')
            combined['actors']=32
            log.write_text('JS: WHOLE_ENGINE_COMBINED '+json.dumps(combined))
            verify_state(root,'combined')
            combined['supported']=0
            log.write_text('JS: WHOLE_ENGINE_COMBINED '+json.dumps(combined))
            with self.assertRaises(RuntimeError):verify_state(root,'combined')
            combined['supported']=32
            log.write_text('JS: WHOLE_ENGINE_COMBINED '+json.dumps(combined))
            (root/'invocation.json').write_text(json.dumps({'graphics_policy':'portable'}))
            with self.assertRaises(RuntimeError):verify_state(root,'combined')
            combined['backend']='cpu'
            log.write_text('JS: WHOLE_ENGINE_COMBINED '+json.dumps(combined))
            verify_state(root,'combined')

    def test_same_frame_completion_uses_overlap_and_keeps_latency_separate(self):
        metadata = dict(gpu_clock_calibration=dict(cpu_before_ns=0,cpu_after_ns=0,gpu_ns=0),
                        gpu_clock_calibration_end=dict(cpu_before_ns=10000000,cpu_after_ns=10000000,gpu_ns=10000000))
        frames = [dict(frame_id=42,cpu_start_ns=0,cpu_end_ns=5000000)]
        gpu = [dict(frame_id=42,passes=[dict(name='Whole runtime frame',pending=False,
                    gpu_start_ns=2000000,gpu_end_ns=7000000,submitted_cpu_ns=0)])]
        result = frame_completion(frames,gpu,metadata)
        self.assertEqual(result['p99_ms'],7)
        self.assertFalse(result['p99_completion_within_5ms'])
        self.assertNotIn('average_fps',result)
        gpu[0]['passes'][0]['gpu_end_ns']=4000000
        self.assertEqual(frame_completion(frames,gpu,metadata)['p99_ms'],5)
        with self.assertRaises(ValueError):
            frame_completion(frames,[],metadata)

    def test_regression_gate_rejects_changed_loading_policy(self):
        identity = dict(workload_sha256='content', project_sha256='project', controls={},
                        duration_seconds=20, resolution='1280x720', graphics_policy='4.6',
                        cpu_model='reference', gpu_model='reference', gpu_driver='same',
                        cap_hz=0, capture_policy='none', profile=True, native_capture_schema=3)
        sample = dict(identity=identity, summary=dict(samples=2000, p99_ms=4, worst_ms=5))
        old = [copy.deepcopy(sample) for _ in range(3)]
        new = [copy.deepcopy(sample) for _ in range(3)]
        for row in new: row['identity']['warmup_seconds'] = 10
        with self.assertRaisesRegex(ValueError, 'warm-up policy'):
            compare(old, new)
        for row in old: row['identity']['warmup_seconds'] = 10
        self.assertTrue(compare(old, new)['regression_pass'])

    def test_regression_gate_rejects_unmatched_or_incomplete_evidence(self):
        identity = dict(workload_sha256='content', project_sha256='project', controls={},
                        duration_seconds=20, resolution='1280x720',
                        graphics_policy='4.6', cpu_model='reference',
                        gpu_model='reference', gpu_driver='same', cap_hz=0, capture_policy='none', profile=True, native_capture_schema=3)
        old = [dict(identity=identity, summary=summarize([10.] * 1000)) for _ in range(3)]
        new = copy.deepcopy(old)
        new[0]['identity'] = dict(identity, resolution='640x360')
        with self.assertRaises(ValueError):
            compare(old, new)
        new = copy.deepcopy(old)
        new[0]['identity'] = dict(identity, project_sha256='a different game')
        with self.assertRaises(ValueError):
            compare(old, new)
        with self.assertRaises(ValueError):
            compare(old[:1], old)
        new = copy.deepcopy(old)
        new[0]['identity'] = dict(identity, capture_policy='different frame pacing')
        with self.assertRaises(ValueError):
            compare(old, new)
        new = copy.deepcopy(old)
        new[0]['identity'] = dict(identity, native_capture_schema=2)
        with self.assertRaises(ValueError):
            compare(old, new)
        new = copy.deepcopy(old)
        new[1]['dropped_events'] = 1
        with self.assertRaises(ValueError):
            compare(old, new)
        new = copy.deepcopy(old)
        for run in new:
            run['summary'] = summarize([12.] * 1000)
        self.assertFalse(compare(old, new)['regression_pass'])
        result = compare(old, old)
        self.assertTrue(result['regression_pass'])
        self.assertFalse(result['candidate_p99_120fps'])
        self.assertTrue(result['candidate_p99_60fps'])
        self.assertFalse(result['human_accepted'])
        self.assertIsNone(result['candidate_simulation_time_lost_seconds'])
        lean = copy.deepcopy(old)
        for run in lean:
            run['identity']['profile'] = False
            run['summary'].update(physics_discarded_seconds=.1,
                                  incoming_delta_clipped_seconds=.75,
                                  total_simulation_time_lost_seconds=.85)
        self.assertEqual(compare(lean, lean)['candidate_simulation_time_lost_seconds'], .85)
        lean[0]['summary']['total_simulation_time_lost_seconds'] = None
        self.assertIsNone(compare(lean, lean)['candidate_simulation_time_lost_seconds'])

    def test_percentiles_and_lows(self):
        values = [1.] * 990 + [10.] * 9 + [100.]
        result = summarize(values)
        self.assertEqual(result['p99_ms'], 1.)
        self.assertEqual(result['worst_ms'], 100.)
        self.assertAlmostEqual(result['one_percent_low_fps'], 1000 / 19)
        self.assertAlmostEqual(result['point_one_percent_low_fps'], 10.)
        self.assertAlmostEqual(result['average_fps'], 1000000 / sum(values))

    def test_consecutive_hitches_and_real_budget(self):
        result = summarize([1, 20, 25, 1, 60])
        hitch = result['hitches'][str(16.666666667)]
        self.assertEqual(hitch['frames'], 3)
        self.assertEqual(hitch['longest_sequence_frames'], 2)
        self.assertEqual(hitch['longest_sequence_ms'], 60)
        self.assertFalse(result['p99_60fps'])

    def test_overlap_and_independent_device_clock(self):
        self.assertEqual(merge_intervals([(0, 10), (2, 4), (8, 15), (20, 25)]), [(0, 15), (20, 25)])
        start = {'cpu_before_ns': 100, 'cpu_after_ns': 120, 'gpu_ns': 10**18}
        end = {'cpu_before_ns': 1100, 'cpu_after_ns': 1120, 'gpu_ns': 10**18 + 1000}
        convert, uncertainty = clock_mapping(start, end)
        self.assertEqual(convert(10**18 + 500), 610)
        self.assertEqual(uncertainty, 10)
        with self.assertRaises(ValueError):
            clock_mapping(end, start)

    def test_invalid_samples_do_not_manufacture_pass(self):
        for values in [[], [0], [-1], [math.nan], [math.inf]]:
            with self.assertRaises(ValueError):
                summarize(values)
        with self.assertRaises(ValueError):
            percentile([], .99)


if __name__ == '__main__':
    unittest.main()
