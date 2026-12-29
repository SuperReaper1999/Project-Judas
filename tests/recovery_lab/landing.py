"""Exercise a fall on a raised landing, then walk down onto a second slab."""
import argparse
import json
import math
from pathlib import Path

from civilian import HERE, configure, digest, prepare, read_log, run, verify


def landing(scene, top=1, edge=-.5, drop=.08):
    floor = scene[scene.index('object 1 "Floor"'):scene.index('object 3 "Uniform gravity"')]

    def slab(label, height, center, color):
        return (floor.replace('1 "Floor"', label)
                .replace('0 -0.3 0', f'0 {height-.3:.6f} {center}')
                .replace('25 0.3 25', '2 0.3 2')
                .replace('0.18 0.23 0.30', color))

    upper = slab('1 "Landing"', top, edge+2, '0.18 0.23 0.30')
    lower = slab('2 "Walkway"', top-drop, edge-2, '0.32 0.46 0.38')
    performer = 'object 10 "Performer"\n  position 0 0 0'
    assert scene.count(performer) == 1
    return scene.replace(floor, upper+lower).replace(
        performer, f'object 10 "Performer"\n  position 0 {top} 0')


def check_transfer(rows):
    motor = rows['motor']
    # The first observations straddle the queued authority change.
    supported = motor[1:]
    assert all(p[4] for p in supported)
    switch = next(i for i, p in enumerate(supported) if p[6] == '2')
    assert switch >= 20 and len(supported)-switch >= 24
    assert all(p[6] == '1' for p in supported[:switch])
    assert all(p[6] == '2' for p in supported[switch:])
    assert supported[switch][5] == 'Walk'
    assert all(abs(p[2]-1) < .005 for p in motor[2:22])
    assert all(abs(p[2]-.92) < .005 for p in motor[-24:])
    remaining = supported[switch][3]-motor[-1][3]
    assert -.8 < supported[switch][3] < -.5
    assert remaining > .2
    assert abs(motor[22][2]-motor[-1][2]-.08) < .001
    return dict(switch_tick=supported[switch][0], after_switch_m=remaining,
                descent_m=motor[22][2]-motor[-1][2])


def compare(fresh, cold):
    state, = cold['restored']
    assert state['admitted'] and state['loaded'] == 4 and not state.get('transferred')
    assert fresh['admit'][0][0] < cold['rise'][0][0] < 109
    assert 'admit' not in cold
    # Previous drive telemetry is absent only on the first restored callback.
    assert fresh['rise'][-len(cold['rise'])+1:] == cold['rise'][1:]
    assert cold.get('release') == fresh.get('release')
    if 'motor' in fresh:
        assert cold['motor'][:len(fresh['motor'])] == fresh['motor']
    poses = {p[0]:p[1:] for p in fresh['pivot']}
    error = [math.dist(p[1:], poses[p[0]]) for p in cold['pivot'] if p[0] in poses]
    assert len(error) >= 10 and max(error) < 1e-5
    return max(error)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--graphics', choices=['opengl', 'vulkan'], default='opengl')
    parser.add_argument('--size', choices=['1280x720', '1920x1080'], default='1280x720')
    args = parser.parse_args()
    if not __debug__:
        parser.error('Run without Python optimization so verification is enabled')
    build, root = args.build.resolve(), args.output.resolve()
    root.mkdir(parents=True)
    lab = prepare(build, root)
    path = lab/'Scenes/studio.judas'
    scene = landing(path.read_text())
    files = [build/'judas', build/'judas_model_import_cli', lab/'Assets/models/performer.judasmodel',
             HERE/'civilian.js', HERE/'civilian.py', HERE/'landing.py']
    report = dict(graphics=args.graphics, size=args.size, sha256={f.name:digest(f) for f in files})
    for name, moving in [('clear', False), ('unsafe', True)]:
        folder = root/name
        folder.mkdir()
        configure(lab, scene, .55, 1, moving=moving)
        report['sha256'][name+'.judas'] = digest(path)
        for cold in [False, True]:
            shots = [40] if cold else ([225] if moving else [102, 225, 405, 478])
            # Keep both saves inside the admitted brace, before support motion.
            log = run(build, lab, folder, args.graphics, args.size, cold,
                      save=187, shots=shots)
            rows = read_log(log, args.graphics, cold)
            result = verify(rows, 'A', 'support' if moving else None, cold, committed=cold and not moving)
            if not moving:
                result.update(check_transfer(rows))
            if cold:
                result['reload_peak_m'] = compare(fresh, rows)
            else:
                fresh = rows
                assert rows['admit'][0][1] == 'ready'
                if moving:
                    assert rows['fall'] == clear['fall']
                    assert rows['rise'][:109] == clear['rise'][:109]
                    assert rows['moving'][0][0] == 110
                else:
                    clear = rows
            key = name + ('_cold' if cold else '')
            report[key] = result
            print(key, result)
    configure(lab, scene, .55, 1)
    (root/'results.json').write_text(json.dumps(report, indent=2)+'\n')


if __name__ == '__main__':
    main()
