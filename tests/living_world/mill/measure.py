"""Run the same presented tour at two sizes and collect separate CPU profiles."""
import csv
import json
import math
import os
from pathlib import Path
import subprocess
import sys

player, project, out = [Path(x).resolve() for x in sys.argv[1:]]
out.mkdir(parents=True)
results = {}
control = None


def percentiles(values):
    ordered = sorted(values)
    return {f'p{p}': round(ordered[math.ceil(len(values)*p/100)-1], 4) for p in (50, 95, 99)} | {'max': max(ordered)}


def profile_rows(trace):
    capture = json.loads(trace.read_text())
    diagnostics = capture['diagnostics']
    assert not any(diagnostics[k] for k in ('dropped_events', 'incomplete_scopes', 'truncated_records'))
    rows = []
    for frame in capture['frames']:
        steps = frame['fixed']['steps']
        if not steps:
            continue
        assert len(steps) == 1
        scopes = [s for s in frame['scopes'] if s['thread'] == frame['main_thread']]
        def costs(label):
            return [s['inclusive_ns']/1e6 for s in scopes if s['name'] == label]
        script = costs('JudasJS fixedUpdate')
        motor = costs('Character motors')
        ai = costs('Utility AI decision')
        assert len(script) == 1 and motor
        rows.append(dict(step=steps[0]['id'], fixed=(steps[0]['end_ns']-steps[0]['start_ns'])/1e6,
                         script=script[0], decision=sum(ai), scriptOther=script[0]-sum(ai),
                         motors=sum(motor), decisions=len(ai)))
    assert len(rows) >= 100 and sum(r['decisions'] for r in rows) > 0
    return rows


def write_csv(path, rows):
    with path.open('w') as stream:
        writer = csv.DictWriter(stream, fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)


def run(api, size, full, rep, profile=False):
    global control
    name = f'{api}-{size}-{rep}-'+('detailed' if full else 'scheduled')
    folder = out/name
    folder.mkdir()
    route = folder/'tour.route'
    # Move through Central and back into West. First market receipts occur on the return.
    route.write_text('FRAMES 361\nFRAME_SECONDS 0.016666667\nPRESENT_ALL\nLOG_EVERY 400\n'
                     + ('TAP C 0\n' if full else '') + 'TAP A 12\nTAP A 180\n'
                     + ('' if full else 'TAP C 356\n') + 'TAP F 360\n')
    env = dict(os.environ, JUDAS_TEST_SCRIPT=str(route), JUDAS_GRAPHICS=api,
               JUDAS_WINDOW_SIZE=size, XDG_DATA_HOME=str(folder/'data'), SDL_AUDIODRIVER='dummy',
               XDG_CONFIG_HOME=str(folder/'config'), XDG_CACHE_HOME=str(out/'cache'),
               XDG_STATE_HOME=str(folder/'state'))
    for key in list(env):
        if key == 'JUDAS_PROFILE' or key.startswith('JUDAS_PROFILE_'):
            del env[key]
    trace = folder/'profile.json'
    if profile:
        env.update(JUDAS_PROFILE='1', JUDAS_PROFILE_DEPTH='10', JUDAS_PROFILE_SCRIPTS='1',
                   JUDAS_PROFILE_OUTPUT=str(trace))
    command = [player, project]
    if sys.platform == 'linux' and Path('/usr/bin/time').is_file():
        command = ['/usr/bin/time', '-f', 'rssKiB=%M', *command]
    with (folder/'player.log').open('w') as log, (folder/'graphics.log').open('w') as err:
        subprocess.run(command, cwd=folder, env=env, stdout=log,
                       stderr=err, check=True, timeout=360)
    lines = (folder/'player.log').read_text().splitlines() + (folder/'graphics.log').read_text().splitlines()
    # The Vulkan compatibility layer can also log API=OpenGL.
    marker = 'created Vulkan device' if api == 'vulkan' else 'created OpenGL'
    assert any(l.startswith('[Graphics] '+marker) for l in lines), name
    end, = [json.loads(l[9:]) for l in lines if l.startswith('JS: MILL ')]
    assert end['full'] and end['x'] == 0 and all(r['near'] for r in end['rows'])
    assert (end['abstract'] == 0) == full
    receipts = [r['town']['lots'][0]['receipt'] for r in end['rows']]
    assert all(receipts)
    tasks = [[r['town']['vale']['people'][0][k] for k in ('work','meals')] for r in end['rows']]
    checks = dict(receipts=receipts, tasks=tasks, tick=end['tick'])
    if control is None:
        control = checks
    assert checks == control, (checks, control)
    raw = [dict(v.split('=',1) for v in l.split() if '=' in v) for l in lines if l.startswith('[HarnessPresent]')]
    assert len(raw) == 361
    assert all(r['width']+'x'+r['height'] == size and int(r['steps']) == 1 and
               float(r['discarded']) == float(r['clipped']) == 0 for r in raw)
    result = dict(checks=checks, detailed=end['body'], scheduled=end['abstract'],
                  rssKiB=next((int(l[7:]) for l in lines if l.startswith('rssKiB=')), None))
    if profile:
        rows = profile_rows(trace)
        # Exclude the final F inspection, and its reporting frame.
        rows = [r for r in rows if r['step'] < 357]
        write_csv(folder/'cpu.csv',rows)
        result.update(samples=len(rows), steps=[rows[0]['step'],rows[-1]['step']],
                      decisionCalls=sum(r['decisions'] for r in rows),
                      **{k:percentiles([r[k] for r in rows]) for k in ('fixed','script','decision','scriptOther','motors')})
        trace.unlink()
    else:
        rows = [dict(frame=int(r['frame']), intervalMs=float(r['intervalMs'])) for r in raw
                if 40 <= int(r['frame']) <= 355]
        assert [r['frame'] for r in rows] == list(range(40,356))
        write_csv(folder/'present.csv',rows)
        result.update(samples=len(rows), present=percentiles([r['intervalMs'] for r in rows]),
                      startup=percentiles([float(r['intervalMs']) for r in raw if 1 <= int(r['frame']) < 40]))
    results[name] = result
    (out/'metrics.json').write_text(json.dumps(results,indent=2)+'\n')
    print(name,result.get('present',result.get('fixed')),flush=True)


if __name__ == '__main__':
    for api in ('opengl','vulkan'):
        for size in ('1280x720','1920x1080'):
            for rep in range(2):
                for full in ((True,False) if rep == 0 else (False,True)):
                    run(api,size,full,rep)
    for api in ('opengl','vulkan'):
        for size in ('1280x720','1920x1080'):
            for full in (True,False):
                run(api,size,full,'profile',True)
