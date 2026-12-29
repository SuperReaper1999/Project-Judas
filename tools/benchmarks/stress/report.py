"""Verify desktop runs, join asynchronous snapshots by frame ID and rank full intervals."""
import argparse
import gzip
import hashlib
import json
from pathlib import Path
import re
from statistics import median
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from performance.metrics import percentile, simulation_loss

COUNT = 180
SIZES = {720:1280, 1080:1920}
SCOPES = ['Play frame', 'Fixed simulation step', 'Physics contact phase ownership',
          'JudasJS fixedUpdate', 'Character motors', 'World render submission',
          'Lighting shadow planning', 'Swap present wait', 'Benchmark observation']


def check(test, message):
    if not test:
        raise ValueError(message)


def digest(data):
    return hashlib.sha256(json.dumps(data, sort_keys=True).encode()).hexdigest()


def distribution(values):
    ordered = sorted(values)
    if not ordered:
        return None
    return dict(p50=median(ordered), p95=percentile(ordered,.95),
                p99=percentile(ordered,.99), maximum=ordered[-1])


def read_rows(path):
    with gzip.open(path, 'rt') as stream:
        return [json.loads(line) for line in stream]


def gpu_times(frames, snapshots, name='Whole runtime frame'):
    # A snapshot may describe warmup, be pending, or arrive too late.
    # Never use the nearest frame, next sample, or the CPU wall time instead.
    by_id = {}
    for row in snapshots:
        tag = row['frame_id']
        check(tag not in by_id, 'duplicate GPU snapshot')
        valid = [g for g in row['passes'] if g['name'] == name and
                 not g['pending'] and g['gpu_end_ns'] > g['gpu_start_ns'] and g['ms'] > 0]
        by_id[tag] = valid[0] if len(valid) == 1 else None
    samples = []
    for frame in frames:
        g = by_id.get(frame['frame_id'])
        tagged = g and frame['cpu_start_ns'] <= g['submitted_cpu_ns'] <= frame['cpu_end_ns']
        samples.append(g['ms'] if tagged else None)
    return samples


def shadow_mix(frame):
    # This relation is valid for one main view, no auxiliary cameras.
    # One selected spot consumes one chart, one point consumes six.
    w, c = frame['observed'], frame['counters']
    requested = c.get('Shadow sources requested', 0)
    selected = c.get('Shadow sources selected', 0)
    extra = w['redrawn'] + w['reused'] - w['sun'] - selected
    check(w['aux'] == 0 and requested == w['points'] + w['spots'] and
          0 <= selected <= min(w['budget'], requested) and extra % 5 == 0,
          'unresolved shadow budget or chart mix')
    points = int(extra/5)
    spots = int(selected) - points
    check(0 <= points <= w['points'] and 0 <= spots <= w['spots'], 'invalid point/spot mix')
    return w['points'], w['spots'], points, spots


def messages(log, marker):
    return [json.loads(line.split(marker+' ', 1)[1]) for line in log.splitlines()
            if line.startswith('JS: '+marker+' ')]


def check_scene(case, work, log, replay):
    w = work[0]
    motion = len({tuple(o['track']) for o in work if 'track' in o})
    evidence = {'poses':motion}
    if case == 'lucifer':
        check(motion > 1 and (w['points'],w['spots']) == (5,3), 'missing patrol or lamps')
    if case == 'freight':
        check(replay and work[0]['eye'][1]<3 and work[-1]['eye'][1]>49 and
              all(o['sun']>0 for o in work), 'missing street, climb or daylight')
    if case.startswith('hall-'):
        z = [o['eye'][2] for o in work]
        if replay:
            check(z[0] > 14 and z[-1] < -3.9 and all(a>b for a,b in zip(z,z[1:])),
                  'camera missed depot doors')
    if case.startswith('shell-'):
        moving = not case.endswith('-rest')
        physics = case.startswith(('shell-physics','shell-both'))
        lit = case.startswith(('shell-lights','shell-both'))
        check(all(o['dynamic'] == (96 if physics else 0) and
                  (o['points'],o['spots']) == ((2,2) if lit else (0,0)) for o in work),
              'room configuration')
        direct = case.startswith('shell-direct')
        if direct:
            check(all(o['lights']==4 and o['redrawn']==o['reused']==0 for o in work),
                  'unshadowed lamp control')
        if moving and (physics or lit or direct):
            check(motion > 1, 'no motion in active room')
        if physics and moving:
            check(max(o['contacts'] for o in work)>0 and median(o['awake'] for o in work)>0,
                  'no active cargo contacts')
        if physics and not moving:
            # Sleeping against the static floor produces no new contact rows.
            check(motion==1 and all(o['awake']==0 and abs(o['track'][1]-.28)<.0001 for o in work),
                  'cargo did not settle on the floor')
        if lit and not moving:
            check(all(o['redrawn']==0 and o['reused']==14 for o in work), 'resting chart invalidation')
        if lit and moving:
            check(max(o['redrawn'] for o in work) > 0, 'missing shadow invalidation')
    if case.startswith(('active-', 'arcade-')):
        count = 128+int(case.split('-')[-1])
        check(motion > 1 and all(o['dynamic'] == count for o in work)
              and max(o['contacts'] for o in work)>0, 'arcade motion, count or contacts')
        if case.startswith('active-'):
            check(median(o['awake'] for o in work) > 128, 'loose cargo did not wake')
    if case.startswith('observers-') and replay:
        n = int(case.split('-')[-1])
        records = messages(log, 'OBSERVATIONS')
        check(motion > 1 and len(records) == n and
              sorted(r[0] for r in records) == list(range(10,10+n))
              and all(r[1] > 301 and r[2] for r in records), 'observer work')
        evidence.update(hits_per_step=sum(r[1] for r in records)/301,
                        observation_hash=digest(records))
    if case.startswith('mill-'):
        ledger, = messages(log, 'MILL')
        detailed = case == 'mill-detailed'
        check(ledger['tick'] == 304 and ledger['full'] == detailed and len(ledger['rows']) == 6
              and sum(r['near'] for r in ledger['rows']) == (6 if detailed else 2)
              and all(sum(r['physical']+r['remote']) > 0 for r in ledger['rows'])
              and motion>1, 'missing resident progression')
        evidence.update(physical=ledger['body'], distant=ledger['abstract'], ledger=digest(ledger))
    if case == 'combined' or case.startswith('all-'):
        combined = messages(log, 'WHOLE_ENGINE_COMBINED')
        terrain = messages(log, 'WHOLE_ENGINE_TERRAIN')
        check(terrain and terrain[-1]['ready'] and not terrain[-1]['busy'] and
              all(o['gpu_particles'] > 0 and o['grids'] > 0 for o in work), 'terrain readiness')
        check(len(combined) >= 3 and all(s['actors']==s['supported']==32 and
              s['live']==5000 and s['backend']=='gpu' for s in combined[-3:]), 'actors or particles')
        evidence.update(actors=32, particles=5000)
    if case.startswith('all-'):
        receipts = messages(log, 'MARKET_WORK')
        cargo = 16 if case == 'all-typical' else 64
        check(motion > 1 and len(receipts) >= 3 and all(
            r['queries']==4*r['tick'] and r['cargo']==cargo and r['rolling']>0 and
            r['snapshotTriangles']>0 and r['geometryUploads']>0 and r['queryFailures']==0
            for r in receipts[-3:]), 'missing market work')
        check(receipts[-1]['turns']>receipts[-3]['turns'] and
              receipts[-1]['pushes']>receipts[-3]['pushes'], 'stalled market')
        evidence.update(turns=receipts[-1]['turns'], cargo=cargo, pushes=receipts[-1]['pushes'])
    return evidence


def inspect(folder, cases=None):
    meta = json.loads((folder/'capture.json').read_text())
    run = json.loads((folder/'run.json').read_text())
    log = (folder/'log').read_text()
    if (folder/'graphics').exists():
        log += '\n' + (folder/'graphics').read_text()
    check(not re.search(r'lost device|device lost|VK_ERROR_DEVICE_LOST', log, re.I),
          'device loss reported during launch or capture')
    name, api, height = meta['case'], meta['api'], meta['height']
    width, replay = SIZES[height], not meta['realtime']
    size = f'{width}x{height}'
    mode = 'profile' if meta['profile'] else 'wall'
    check(folder.name==f'{name}-{api}-{height}-{mode}', 'mislabelled folder')
    if cases is not None:
        spec = cases[name]
        cmd = meta['command']
        check(run['project']==spec['project'] and run['tracked_object']==(spec['track'] or 0)
              and run['input_sequence']==spec.get('sequence', [])
              and ('--pulse' in cmd)==spec['pulse'] and
              (not spec['pulse'] or cmd[cmd.index('--pulse')+1]=='key:M'), 'wrong route')
    check(not run['exit'] and not run['resource_failures'] and not run['script_fault']
          and run['frames']==192 and run['profile']==meta['profile']
          and run['fixed_replay']==replay and run['end_capture']
          and run['input_sequence_events']==len(run['input_sequence']), 'incomplete run')
    check(run['graphics_backend']==api and run['cap_hz']==0 and run['swap_interval']==0
          and run['build_identity']['configuration']=='Release'
          and (run['drawable_width'],run['drawable_height'])==(width,height)
          and not run['inactive_sample_frames'] and run['shadow_budget']==4, 'presentation mismatch')
    rows = read_rows(folder/'frames.jsonl.gz')
    check([r['index'] for r in rows]==list(range(192)), 'incomplete sample or missing tail')
    frames = rows[:COUNT]
    wall = [f['interval_ms'] for f in frames]
    start = run['sample_start_steady_ns']
    end = start + sum(round(t*1e6) for t in wall)
    check(start < end <= run['sample_end_steady_ns'], 'invalid timing boundaries')
    activity = [s.split() for s in (folder/'activity').read_text().splitlines()]
    active = [s for s in activity if start <= int(s[0]) <= end]
    check(active and all(s[1]==s[2] and s[3]=='1' and s[4]==size for s in active),
          'window size or foreground mismatch')
    check('llvmpipe' not in run['renderer'].lower() and 'lavapipe' not in run['renderer'].lower()
          and 'swiftshader' not in run['renderer'].lower(), 'software renderer')
    if api == 'vulkan':
        swaps = re.findall(r'\[Vulkan swapchain\] (\d+x\d+) mode=(\d+)', log)
        if swaps:
            check(swaps[-1] == (size,'0'), 'unexpected final Vulkan swapchain')
    check(len(meta['images'])==2 and all(i['size']==[width,height] and max(i['stddev'])>2
          for i in meta['images'].values()), 'blank or wrong-size capture')
    work = [f['observed'] for f in frames]
    check(all((o['width'],o['height'])==(width,height) and o['budget']==4 and o['draws']>0
          and o['visible']>0 and o['triangles']>0 and o['render_scale']==1 for o in work),
          'invalid workload')
    if replay:
        check(run['actual_warmup_frames']==120 and all(f['steps']==1 and not f['cap_reached']
              and not f['discarded_seconds'] and not f['incoming_delta_clipped_seconds']
              for f in frames), 'replay tick mismatch')
    worst = wall.index(max(wall))
    fields = ['visible','draws','triangles','dynamic','awake','contacts','redrawn','reused','shadow_bytes']
    # GL can batch draws that Vulkan submits separately. The optional
    # depth prepass filters small footprints by viewport pixels. Compare
    # triangles across backends at equal extent, draw calls within a cell.
    state = [{k:v for k,v in w.items() if k not in ('width','height','draws','triangles')} for w in work]
    loss = simulation_loss(frames, profiled=meta['profile'], clock_telemetry=run.get('clock_telemetry'))
    check(loss['total_simulation_time_lost_seconds'] is not None, 'clock evidence missing')
    summary = dict(state=digest(state), triangles=digest([o['triangles'] for o in work]), case=name, api=api, height=height, profiled=meta['profile'], replay=replay,
                   binary=meta['player_sha256'], renderer=run['renderer'], wall=distribution(wall),
                   revision=run['build_identity']['source_revision'], start_ns=start, end_ns=end,
                   size=size, interval=run['swap_interval'], cap=run['cap_hz'],
                   work=digest(work), scene=check_scene(name, work, log, replay), worst_index=worst,
                   over60=sum(t>16.67 for t in wall), over120=sum(t>8.33 for t in wall),
                   peak_mib=max(int(s[5]) for s in active)/2**20, focus_samples=len(active),
                   steps=sum(f['steps'] for f in frames), capped=loss['physics_cap_frames'],
                   discarded=loss['physics_discarded_seconds'], clipped=loss['incoming_delta_clipped_seconds'],
                   lost=loss['total_simulation_time_lost_seconds'], elapsed=sum(wall)/1000,
                   tick_frames=sum(f['steps']>0 for f in frames),
                   worst_sequence=wall[max(0,worst-3):worst+4],
                   loads={k:[fn(o[k] for o in work) for fn in (min,median,max)] for k in fields})
    if meta['profile']:
        # Cumulative process totals cover loading and warmup. A nonzero first
        # reading has no previous sample, so do not use its CPU scopes.
        totals = {(f['scope_dropped_total'], f['records_truncated_total']) for f in frames}
        check(len(totals)==1, 'diagnostic loss inside measurement')
        initial = totals.pop()
        measured = frames[1:] if any(initial) else frames
        summary.update(initial_loss=initial, cpu_count=len(measured))
        check(all('Play frame' in f['phases_ms'] and 'World render submission' in f['phases_ms']
                  and (not f['steps'] or 'Fixed simulation step' in f['phases_ms'])
                  for f in measured), 'incomplete CPU scope set')
        check(all(b['frame_id']==a['frame_id']+1 for a,b in zip(frames,frames[1:])), 'frame ID gap')
        if api == 'vulkan':
            check(all(f['vulkan_trace']['present_mode']==0 for f in frames), 'Vulkan not immediate')
        snapshots = read_rows(folder/'gpu.jsonl.gz')
        gpu = gpu_times(frames, snapshots)
        summary['passes'] = {}
        for name in ('Main camera', 'World opaque geometry'):
            times = gpu_times(frames, snapshots, name)
            valid = [v for v in times if v is not None]
            summary['passes'][name] = dict(count=len(valid), worst_wall_ms=times[worst],
                                           timing=distribution(valid))
        counters = ['Physics CCD continuous inclusive ms', 'Physics CCD geometry inclusive ms',
                    'Physics CCD geometry calls', 'Physics CCD pair evaluations',
                    'Physics CCD macro accepted events', 'Physics CCD incident pair visits',
                    'Physics CCD active bodies','Physics CCD frontier sweep inclusive ms',
                    'Physics CCD query frozen batch wall ms', 'Physics CCD query worker lanes',
                    'Shadow static owners visited', 'GPU particle live (delayed sample)']
        summary['counters'] = {k:distribution([f['counters'].get(k,0) for f in measured])
                               for k in counters if any(k in f['counters'] for f in measured)}
        if meta['case'].startswith('shell-') and not meta['case'].endswith('-rest'):
            ticks = [f['counters'].get('Hall drive ticks') for f in frames]
            check(ticks == list(range(1,COUNT+1)) if replay else any(ticks), 'missing drive edge')
        cpu = {k:distribution([f['phases_ms'].get(k,0) for f in measured]) for k in SCOPES}
        summary.update(cpu=cpu, gpu=distribution([v for v in gpu if v is not None]),
                       gpu_count=sum(v is not None for v in gpu), worst_gpu=gpu[worst],
                       worst_frame=frames[worst]['frame_id'], worst_cpu=frames[worst]['phases_ms'] if worst or not any(initial) else None,
                       mix=sorted(set(shadow_mix(f) for f in frames)))
    return summary


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('campaigns', type=Path, nargs='+')
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--matrix', type=Path, help='require every case in this input directory, both modes and all four cells')
    args = parser.parse_args()
    cases = json.loads((args.matrix/'cases.json').read_text()) if args.matrix else None
    results = {}
    errors = []
    for campaign in args.campaigns:
        for folder in sorted(campaign.glob('*-*')):
            if not folder.is_dir():
                continue
            try:
                check(folder.name not in results, 'duplicate case')
                results[folder.name] = inspect(folder, cases)
            except (ValueError, OSError, KeyError) as exc:
                errors.append(f'{folder}: {exc}')
    if not results:
        errors.append('no complete captures')
    if cases is not None:
        for case in cases:
            for backend in ('opengl','vulkan'):
                for height in SIZES:
                    for mode in ('wall','profile'):
                        label = f'{case}-{backend}-{height}-{mode}'
                        if label not in results:
                            errors.append('missing '+label)
            cells = [v for v in results.values() if v['case']==case]
            if any(not v['replay'] for v in cells):
                errors.append(case+': matrix requires fixed replay')
            if len({(v['state'],digest(v['scene'])) for v in cells})>1:
                errors.append(case+': different work across matrix')
            for height in SIZES:
                if len({v['triangles'] for v in cells if v['height']==height})>1:
                    errors.append(f'{case}: triangle sequence differs across backends at {height}p')
    if len({(v['binary'],v['renderer'].split(' / ')[-1].split('/')[0],v['replay'])
            for v in results.values()}) > 1:
        errors.append('mixed binaries, graphics devices or clock policies')
    for k,v in results.items():
        pair = results.get(k.removesuffix('-wall')+'-profile')
        if not v['profiled'] and v['replay'] and pair and (v['work'],v['scene'])!=(pair['work'],pair['scene']):
            errors.append(k+': different profiled work')
    args.output.write_text(json.dumps(dict(results=results, errors=errors), indent=2)+'\n')
    for k,v in sorted(results.items(), key=lambda e:-e[1]['wall']['p50']):
        if not v['profiled']:
            t = v['wall']
            print(f"{k:43} {t['p50']:6.2f} {t['p95']:6.2f} {t['p99']:6.2f} {t['maximum']:7.2f}"
                  f"   {v['over60']:3} {v['over120']:3}")
    if errors:
        raise SystemExit('\n'.join(errors))
