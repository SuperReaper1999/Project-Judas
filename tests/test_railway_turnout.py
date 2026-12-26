"""Drive the authored Railway Turnout Workshop through the native input and save paths."""
import argparse
import csv
import json
import math
import os
from pathlib import Path
import shutil
import subprocess


ROOT = Path(__file__).resolve().parents[1]
WORKSHOP = ROOT / 'projects/railway_turnout_workshop'
PROJECT = 'Railway_Turnout_Workshop.judasproj'
SIZES = ((1280, 720), (1920, 1080))
BACKENDS = ('opengl', 'vulkan')


def checked_track(graph):
    scripts = WORKSHOP / 'Assets/Scripts'
    code = """
import assert from 'node:assert/strict';
const {turnout} = await import(process.argv[2]);
const {stem, through, diverging, berthInset, selectExit} = await import(process.argv[3]);
const state = {selected: through, berth: stem, trip: null};
for (const invalid of [stem, -1]) {
    assert.equal(selectExit(state, invalid), 'invalid');
    assert.deepEqual(state, {selected:through, berth:stem, trip:null});
}
console.log(JSON.stringify({turnout, stem, through, diverging, berthInset}));
"""
    result = subprocess.run(['node', '--input-type=module', '-',
                             (scripts/'track.js').as_uri(), (scripts/'turnout-route.js').as_uri()],
                            input=code, text=True, capture_output=True, timeout=30)
    assert result.returncode == 0, result.stderr
    track = json.loads(result.stdout)
    if graph:
        snapshot = json.loads(graph.read_text())
        assert snapshot['version'] == 1
        assert track['turnout'] in snapshot['nodes'], 'demo turnout differs from editor export'
    return track


def launch(name, command, out, env, timeout=300, **settings):
    stdout = out / f'{name}.log'
    stderr = out / f'{name}.stderr'
    with stdout.open('w') as log, stderr.open('w') as errors:
        subprocess.run(command, cwd=ROOT, env=dict(env, **settings), text=True,
                       stdout=log, stderr=errors, check=True, timeout=timeout)
    if 'JUDAS_GRAPHICS' in settings:
        marker = 'created Vulkan device' if settings['JUDAS_GRAPHICS'] == 'vulkan' else 'created OpenGL'
        assert '[Graphics] ' + marker in stderr.read_text(), (name, marker)
    return stdout, stderr


def read_drive(stdout, stderr):
    samples = (json.loads(line.removeprefix('JudasJSSample '))
               for line in stderr.read_text().splitlines() if line.startswith('JudasJSSample '))
    states = [sample for sample in samples if sample.get('owner') == 40 and 'phase' in sample]
    assert states
    positions = {}
    for fields in csv.reader(stdout.read_text().splitlines()):
        if len(fields) >= 19 and fields[0].isdecimal():
            positions[int(fields[0])] = tuple(map(float, fields[2:5]))
    assert positions
    return states, positions


def along_route(point, points):
    def distance(a, b):
        delta = tuple(end-start for start, end in zip(a, b))
        length = sum(d*d for d in delta)
        t = sum((x-start)*d for x, start, d in zip(point, a, delta)) / length
        t = min(1, max(0, t))
        return math.dist(point, tuple(x+t*d for x, d in zip(a, delta)))

    return min(distance(a, b) for a, b in zip(points, points[1:]))


def verify_drive(drive, track, route, cold):
    samples, positions = drive
    stem, exit_id = track['stem'], track[route]
    other = track['diverging' if route == 'through' else 'through']
    ports = {port['id']: port for port in track['turnout']['ports']}
    points = next(m['points'] for m in track['turnout']['movements']
                  if (m['from'], m['to']) == (stem, exit_id))
    states = [sample['state'] for sample in samples if sample['phase'] == 'fixedUpdate']

    def trips(from_id, to_id, selected):
        active = [state for state in states if state['trip'] and
                  (state['trip']['from'], state['trip']['to']) == (from_id, to_id)]
        assert active and all(state['selected'] == selected for state in active)
        return active

    outbound = trips(stem, exit_id, exit_id)
    returned = trips(exit_id, stem, other)
    assert any(state['switchResult'] == 'occupied' for state in outbound)
    assert any(state['berth'] == exit_id and state['selected'] == other and not state['trip']
               and state['switchResult'] == 'selected' for state in states)
    assert states[-1]['berth'] == stem and not states[-1]['trip']

    def berth(identifier):
        port = ports[identifier]
        x, y, z = tuple(p - d * track['berthInset'] for p, d in zip(port['position'], port['out']))
        return x, y + .51, z

    arrived = 232 if cold else 362
    assert math.dist(positions[arrived], berth(exit_id)) < .0005, positions[arrived]
    assert math.dist(positions[max(positions)], berth(stem)) < .0005, positions[max(positions)]
    for frame, (x, y, z) in positions.items():
        if not cold or frame > 2:
            assert abs(y - .51) < .0005 and along_route((x, 0, z), points) < .003, (frame, x, y, z)

    restores = [sample['state'] for sample in samples if sample['phase'] == 'restore']
    if cold:
        [restored] = restores
        assert restored['selected'] == exit_id and restored['berth'] == stem
        assert (restored['trip']['from'], restored['trip']['to']) == (stem, exit_id)
        assert 8 < restored['trip']['distance'] < 20 and restored['switchResult'] == 'occupied'
    else:
        assert not restores
    return [state['trip']['distance'] for state in outbound], [state['trip']['distance'] for state in returned]


def trolley_pixels(path, dimensions):
    from PIL import Image

    with Image.open(path) as picture:
        assert picture.size == dimensions, path
        rgb = picture.convert('RGB')
    # The panel covers x=16..456 and y=16..166 on the reference canvas.
    # The original wrapped hint pushed the save result below its lower edge.
    red = rgb.getchannel('R')
    scale = rgb.width / 1280
    def band(top, bottom):
        return red.crop(tuple(round(v * scale) for v in (24, top, 448, bottom))).getextrema()[1]
    assert band(25, 46) > 140, (path, 'workshop title missing')
    assert band(160, 179) < 100, (path, 'turnout status overflows panel')
    pixels = rgb.get_flattened_data() if hasattr(rgb, 'get_flattened_data') else rgb.getdata()
    points = [(i % rgb.width, i // rgb.width) for i, (r, g, b) in enumerate(pixels)
              if r > 115 and r > 1.4*g and g > 1.6*b]
    assert len(points) > 25, path
    return tuple(sum(c) / len(points) for c in zip(*points))


def drive_commands(route, cold, capture, width, height):
    other = 'diverging' if route == 'through' else 'through'
    if cold:
        commands = ['ACTION load 1 2 3', 'WAIT_SERVICES save 30000 2',
                    f'ACTION {other} 1 29 30', f'ACTION {other} 1 245 246',
                    'ACTION dispatch 1 260 261']
        frames, first, last = 620, 20, 232
    else:
        commands = ['ACTION diverging 1 3 4']
        if route == 'through':
            commands.append('ACTION through 1 7 8')
        commands.extend(['ACTION dispatch 1 10 11', f'ACTION {other} 1 110 111',
                         'ACTION save 1 132 133', 'WAIT_SERVICES save 30000 132',
                         f'ACTION {other} 1 375 376', 'ACTION dispatch 1 390 391'])
        frames, first, last = 750, 20, 362
    return '\n'.join([f'FRAMES {frames}', 'FRAME_SECONDS 0.016666667', 'ENTITY 40',
                      *commands, f'EXPECT_VIEWPORT {width} {height} 25',
                      f'SCREENSHOT {first} {capture}-moving.png',
                      f'SCREENSHOT {last} {capture}-parked.png', ''])


def prepare_turnout(build, out, graph, project_name):
    from PIL import Image

    out.mkdir()
    track = checked_track(graph)
    source = out / 'source'
    shutil.copytree(WORKSHOP, source)
    project = source / project_name
    env = dict(os.environ, SDL_AUDIODRIVER='dummy',
               XDG_DATA_HOME=str(out/'data'), XDG_CONFIG_HOME=str(out/'config'),
               XDG_CACHE_HOME=str(out/'cache'), XDG_STATE_HOME=str(out/'state'))
    env.pop('JUDAS_EDITOR_AUTOTEST_1080', None)
    for api in BACKENDS:
        for width, height in SIZES:
            label = f'editor-{api}-{width}x{height}'
            for suffix in ('0.play', '0.drive', '0.capture', '0.resident', '1.quit'):
                (out / f'{label}.{suffix}').touch()
            high = {'JUDAS_EDITOR_AUTOTEST_1080': '1'} if height == 1080 else {}
            _, editor_log = launch(label, [build/'judas_editor', project], out, env,
                                   JUDAS_EDITOR_AUTOTEST=str(out/label), JUDAS_EDITOR_AUTOTEST_PLAY_SIZE='1',
                                   JUDAS_EDITOR_AUTOTEST_PLAY_CYCLES='1', JUDAS_GRAPHICS=api, **high)
            log = editor_log.read_text()
            assert all(s in log for s in ('finished 0', 'diagnostics=0', 'toolbar Stop activated: PASS')), label
            with Image.open(out/f'{label}.0.png') as shot:
                assert shot.size == (width, height), label
            print(label, 'Play and Stop passed', flush=True)
    launch('export', [build/'judas_export', '--native', project, out/'package'], out, env)
    package = out/'relocated'
    (out/'package').rename(package)
    source.rename(out/'source-away')
    return track, package, env


def main(build, out, graph):
    track, package, env = prepare_turnout(build, out, graph, PROJECT)
    for api in BACKENDS:
        for width, height in SIZES:
            arrivals = {}
            for route in ('through', 'diverging'):
                case = f'{api}-{width}x{height}-{route}'
                for cold in (False, True):
                    name = f'cold-{case}' if cold else case
                    capture = out/name
                    script = capture.with_suffix('.txt')
                    script.write_text(drive_commands(route, cold, capture, width, height))
                    logs = launch(name, [package/'judas'], out, env,
                                  JUDAS_TEST_SCRIPT=str(script), JUDAS_TRACE_SCRIPT_STATE='1',
                                  JUDAS_ENGINE_ROOT=str(package/'engine'), JUDAS_GRAPHICS=api,
                                  JUDAS_WINDOW_SIZE=f'{width}x{height}', XDG_DATA_HOME=str(out/'data'/case))
                    outbound, returned = verify_drive(read_drive(*logs), track, route, cold)
                    if cold:
                        assert outbound == warm_outbound[-len(outbound):] and returned == warm_returned
                    else:
                        warm_outbound, warm_returned = outbound, returned
                    moving = trolley_pixels(out/f'{name}-moving.png', (width, height))
                    parked = trolley_pixels(out/f'{name}-parked.png', (width, height))
                    assert moving[1] - parked[1] > height*.16, (name, moving, parked)
                    arrivals[route, cold] = parked
                    print(name, 'route, refusal, return and captures passed', flush=True)
            for cold in (False, True):
                assert arrivals['diverging', cold][0] - arrivals['through', cold][0] > width*.03, arrivals


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('out', type=Path)
    parser.add_argument('--graph', type=Path, help='also match the stored turnout against an editor network export')
    args = parser.parse_args()
    main(args.build.resolve(), args.out.resolve(), args.graph)
