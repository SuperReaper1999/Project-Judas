"""Exercise both bodies, the turnout lock and the two save states in a native export."""
import argparse
import csv
from itertools import groupby
import json
import math
from pathlib import Path
import subprocess

from test_railway_turnout import BACKENDS, SIZES, WORKSHOP, along_route, launch, prepare_turnout


PROJECT = 'Railway_Shared_Turnout.judasproj'


def check_requests():
    module = (WORKSHOP/'Assets/Scripts/turnout-queue.js').as_uri()
    source = """
import assert from 'node:assert/strict';
const {initialQueue, requestRoute, cancelRoute, grantNext} = await import(process.argv[2]);
const state = initialQueue();
const before = structuredClone(state);
assert.equal(requestRoute(state, 'amber', state.berths.blue), 'Invalid destination.');
assert.equal(requestRoute(state, 'unknown'), 'Invalid trolley.');
assert.deepEqual(state, before);
// With both trolleys on the ends, both can request the free stem.
state.berths.amber = 20;
assert.equal(requestRoute(state, 'blue'), 'Request queued.');
assert.equal(requestRoute(state, 'amber'), 'Request queued.');
grantNext(state);
assert.equal(state.trip.trolley, 'blue');
assert.equal(state.waiting.amber.to, 19);
assert.equal(cancelRoute(state, 'blue'), 'Turnout occupied. Release refused.');
assert.equal(state.trip.trolley, 'blue');
"""
    result = subprocess.run(['node', '--input-type=module', '-', module], input=source,
                            text=True, capture_output=True, timeout=30)
    assert result.returncode == 0, result.stderr


def drive_commands(save_mode, cold, capture, width, height):
    # Use physical controls so the shipped key bindings are exercised, including ties.
    save_frame = 140 if save_mode == 'queued' else 735
    if cold:
        shift = save_frame - 2
        frames = 1500 - shift
        commands = ['CONTROL key:L 1 2 3', 'WAIT_SERVICES save 30000 2']
        if save_mode == 'queued':
            commands.append('CONTROL key:3 1 24 25')
            before, after = 160 - shift, 470 - shift
        else:
            before, after = 10, 1190 - shift
    else:
        shift = 0
        frames = 1500
        commands = [
            'CONTROL key:2 1 3 4',
            'CONTROL key:4 1 7 8',
            'CONTROL key:1 1 12 13',
            'CONTROL key:2 1 12 13',
            'CONTROL key:1 1 45 46',
            'CONTROL key:3 1 50 51',
            'CONTROL key:2 1 60 61',
            f'CONTROL key:K 1 {save_frame} {save_frame+1}',
            f'WAIT_SERVICES save 30000 {save_frame}',
        ]
        before, after = 160, 470
    reverse = 760 - shift
    commands.extend([f'CONTROL key:1 1 {reverse} {reverse+1}',
                     f'CONTROL key:2 1 {reverse} {reverse+1}'])
    return '\n'.join([f'FRAMES {frames}', 'FRAME_SECONDS 0.016666667', 'ENTITY 40', *commands,
                      f'EXPECT_VIEWPORT {width} {height} 25',
                      f'SCREENSHOT {before} {capture}-before.png',
                      f'SCREENSHOT {after} {capture}-after.png', ''])


def read_case(stdout, stderr):
    samples = [json.loads(line.removeprefix('JudasJSSample '))
               for line in stderr.read_text().splitlines() if line.startswith('JudasJSSample ')]
    states = [row['state'] for row in samples if row.get('owner') == 40 and row.get('phase') == 'fixedUpdate']
    restored = [row['state'] for row in samples if row.get('owner') == 40 and row.get('phase') == 'restore']
    frames = {}
    for row in csv.reader(stdout.read_text().splitlines()):
        if len(row) >= 31 and row[0].isdecimal():
            amber = tuple(map(float, row[19:22]))
            assert math.dist(amber, tuple(map(float, row[2:5]))) < .0001
            frames[int(row[0])] = (amber, tuple(map(float, row[25:28])))
    assert states and frames
    return states, restored, frames


def verify_state(states, restored, save_mode, cold, track):
    stem, through, diverging = track['stem'], track['through'], track['diverging']
    order = [('amber', stem, through), ('blue', diverging, stem),
             ('blue', stem, diverging), ('amber', through, stem)]
    paths = []
    active = (state['trip'] for state in states)
    for key, samples in groupby(active, lambda t: (t['trolley'],t['from'],t['to']) if t else None):
        if key:
            paths.append((key, [trip['distance'] for trip in samples]))
    expected = order[2:] if cold and save_mode == 'parked' else order
    assert [key for key, _ in paths] == expected
    notices = {state['notice'] for state in states}
    if not cold:
        assert not restored
        assert any(not s['trip'] and s['waiting']['blue'] and s['berths']['amber'] == stem for s in states)
        assert any(not s['trip'] and not any(s['waiting'].values()) and
                   s['notice'] == 'Queued request cancelled.' for s in states)
        assert {'Queued request cancelled.', 'Turnout occupied. Request refused.',
                'Turnout occupied. Release refused.', 'Trolley already queued.'} <= notices
    else:
        [snapshot] = restored
        if save_mode == 'queued':
            assert snapshot['trip']['trolley'] == 'amber' and 10 < snapshot['trip']['distance'] < 20
            assert snapshot['waiting']['blue']['to'] == stem
            assert 'Turnout occupied. Release refused.' in notices
        else:
            assert snapshot['berths'] == {'amber':through,'blue':stem}
            assert not snapshot['trip'] and not any(snapshot['waiting'].values())
    assert states[-1]['berths'] == {'amber':stem,'blue':diverging}
    assert not states[-1]['trip'] and not any(states[-1]['waiting'].values())
    return paths


def verify_poses(frames, save_mode, cold, track):
    home, through, branch = track['stem'], track['through'], track['diverging']
    ports = {port['id']: port for port in track['turnout']['ports']}
    surface = {dest:next(m['points'] for m in track['turnout']['movements']
                         if (m['from'],m['to']) == (home,dest)) for dest in (through,branch)}

    def berth(port):
        x, y, z = (p - d*track['berthInset'] for p, d in zip(ports[port]['position'],ports[port]['out']))
        return x, y+.51, z

    def parked(frame, amber, blue):
        assert math.dist(frames[frame][0],berth(amber)) < .001
        assert math.dist(frames[frame][1],berth(blue)) < .001

    first = 3 if cold else 0
    outbound_parked = (10 if save_mode == 'parked' else 592) if cold else 730
    parked(outbound_parked,through,home)
    parked(max(frames),home,branch)
    last = frames[first]
    moving = []
    minimum_gap = math.inf
    for frame, positions in frames.items():
        if frame < first:
            continue
        minimum_gap = min(minimum_gap, math.dist(*positions))
        displacements = [math.dist(a,b) for a,b in zip(last,positions)]
        assert max(displacements) < .101 and min(displacements) < .0001, (frame,displacements)
        moving.append((frame, next((i for i,d in enumerate(displacements) if d > .0005),None)))
        for (x,y,z), branch_port in zip(positions, (through,branch)):
            assert abs(y-.51) < .0001 and along_route((x,0,z),surface[branch_port]) < .003, (frame,x,y,z)
        last = positions
    assert minimum_gap > 2.25, minimum_gap  # More than both box half-diagonals combined.
    spans = [(key,list(group)[0][0]) for key,group in groupby(moving,lambda sample: sample[1]) if key is not None]
    if cold and save_mode == 'parked':
        assert [key for key,_ in spans] == [1,0]
    else:
        assert [key for key,_ in spans] == [0,1,1,0]
        # The first movement of Blue follows Amber's physically published end pose.
        parked(spans[1][1]-1,through,branch)
    parked(spans[-1][1]-1,through,branch)
    return minimum_gap


def markers(path, dimensions):
    from PIL import Image

    with Image.open(path) as picture:
        assert picture.size == dimensions, path
        width, height = picture.size
        pixels = picture.convert('RGB').load()
    amber, blue = [], []
    for y in range(0,height,2):
        for x in range(width//3, 2*width//3,2):
            r,g,b = pixels[x,y]
            if r > 140 and r > 1.4*g and g > 1.6*b:
                amber.append(y)
            if b > 140 and b > 1.25*g and g > 2*r:
                blue.append(y)
    assert len(amber) > 10 and len(blue) > 10, (path,len(amber),len(blue))
    return sum(amber)/len(amber), sum(blue)/len(blue)


def main(build, out, graph):
    check_requests()
    track, package, env = prepare_turnout(build, out, graph, PROJECT)
    for api in BACKENDS:
        for width, height in SIZES:
            for save_mode in ('queued', 'parked'):
                case = f'{api}-{width}x{height}-{save_mode}'
                for cold in (False, True):
                    name = f'cold-{case}' if cold else case
                    capture = out/name
                    script = capture.with_suffix('.txt')
                    script.write_text(drive_commands(save_mode,cold,capture,width,height))
                    logs = launch(name,[package/'judas'],out,env,
                                  JUDAS_TEST_SCRIPT=str(script), JUDAS_TRACE_SCRIPT_STATE='1',
                                  JUDAS_ENGINE_ROOT=str(package/'engine'), JUDAS_GRAPHICS=api,
                                  JUDAS_WINDOW_SIZE=f'{width}x{height}', XDG_DATA_HOME=str(out/'data'/case))
                    states, restored, frames = read_case(*logs)
                    paths = verify_state(states,restored,save_mode,cold,track)
                    gap = verify_poses(frames,save_mode,cold,track)
                    if cold:
                        for key, distances in paths:
                            assert distances == baseline[key][-len(distances):]
                    else:
                        baseline = dict(paths)
                    before = markers(out/f'{name}-before.png',(width,height))
                    after = markers(out/f'{name}-after.png',(width,height))
                    if cold and save_mode == 'parked':
                        assert after[1] < before[1] - height*.14, (name,before,after)
                    else:
                        assert after[0] < before[0] - height*.15 and after[1] > before[1] + height*.13, (name,before,after)
                    print(f'{name} passed, minimum body centre gap {gap:.3f} m',flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build',type=Path)
    parser.add_argument('out',type=Path)
    parser.add_argument('--graph', type=Path, help='Check the turnout against a saved road network export')
    args = parser.parse_args()
    main(args.build.resolve(), args.out.resolve(), args.graph)
