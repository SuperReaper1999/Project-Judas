"""Exercise the normal desktop player. Run under workspace_storage with a fresh output."""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import subprocess

from prepare import prepare

route = 'TAP F 14\nTAP F 69\n'
frames = 144


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def stats(rows):
    times = sorted(float(r['intervalMs']) for r in rows)
    return dict(n=len(rows), **{f'p{p}': times[math.ceil(len(rows)*p/100)-1] for p in (50, 95, 99)},
                maximum=times[-1], over_16ms=sum(x > 16.67 for x in times),
                worst_frames=sorted([(float(r['intervalMs']), int(r['frame'])) for r in rows], reverse=True)[:5])


def play(player, project, folder, name, api, size, commands, steps, present=False, capture=False):
    script = folder / (name + '.txt')
    image = folder / (name + '.png')
    script.write_text(f'FRAMES {steps}\nFRAME_SECONDS 0.016666667\nLOG_EVERY 60\n' + commands +
                      ('PRESENT_ALL\n' if present else '') +
                      (f'SCREENSHOT 87 {image}\n' if capture else ''))
    env = dict(os.environ, SDL_AUDIODRIVER='dummy', JUDAS_GRAPHICS=api, JUDAS_WINDOW_SIZE=size,
               XDG_CONFIG_HOME=str(folder/'config'), XDG_CACHE_HOME=str(folder.parent/'cache'),
               XDG_DATA_HOME=str(folder/'data'), JUDAS_TEST_SCRIPT=str(script))
    stdout, stderr = folder / (name + '.out'), folder / (name + '.err')
    rss = 0
    with stdout.open('w') as log, stderr.open('w') as err:
        with subprocess.Popen([player, project], cwd=folder, env=env, stdout=log, stderr=err) as child:
            for _ in range(1800):
                try:
                    for line in Path(f'/proc/{child.pid}/status').read_text().splitlines():
                        if line.startswith('VmHWM:'):
                            rss = max(rss, int(line.split()[1]))
                except FileNotFoundError:
                    pass
                try:
                    child.wait(timeout=.1)
                    break
                except subprocess.TimeoutExpired:
                    pass
            else:
                child.kill()
                raise TimeoutError(name)
    text, errors = stdout.read_text(), stderr.read_text()
    assert child.returncode == 0, (stderr, errors[-1500:])
    assert ('created OpenGL' if api == 'opengl' else 'created Vulkan device') in errors
    assert 'no Vulkan surface' not in errors
    samples, states, restores = {}, {}, []
    for line in text.splitlines():
        if line.startswith('JS: ORCHARD '):
            tick, opened, calls, candidates, peak, crates, workers = json.loads(line.split(' ', 2)[2])
            assert tick not in samples and len(workers) == 32 and calls == peak*tick
            assert peak == (32 if name == 'full' else 8)
            assert candidates == calls - (tick//4 if name == 'missing' else 0)
            assert sum(w[3] for w in workers) == crates
            samples[tick] = (opened, crates, workers)
        elif line.startswith('JS: ORCHARD_STATE '):
            data = json.loads(line.split(' ', 2)[2])
            assert data['tick'] not in states
            states[data['tick']] = data
        elif line.startswith('JS: ORCHARD_RESTORE '):
            saved, brains = json.loads(line.split(' ', 2)[2])
            assert brains == [w['brain'] for w in saved['workers']]
            restores.append(saved)
    assert samples and (len(restores) == 1 if name == 'cold' else not restores)
    end = max(samples)
    metrics = dict(tick=end, calls=calls, candidates=candidates, peak=peak, crates=crates,
                   rssKiB=rss, route=sha(script), scene=sha(project.parent/'Scenes/main.judas'))
    if present:
        rows = [dict(word.split('=', 1) for word in line.split() if '=' in word)
                for line in errors.splitlines() if line.startswith('[HarnessPresent]')]
        assert len(rows) == steps and all(r['width']+'x'+r['height'] == size and int(r['steps']) == 1
            and float(r['clipped']) == float(r['discarded']) == 0 and r['capped'] == '0' for r in rows)
        assert min(int(r['visible']) for r in rows) >= 129
        metrics.update(firstActiveMs=float(rows[0]['activeMs']), minVisible=min(int(r['visible']) for r in rows),
                       intervals=sorted(set(r['interval'] for r in rows)), startup=stats(rows[1:24]),
                       steady=stats(rows[24:]), discarded=0, clipped=0, capped=0)
    if capture:
        assert image.read_bytes()[:8] == b'\x89PNG\r\n\x1a\n'
        metrics['image'] = sha(image)
    print(folder.name, name, end, calls, crates, flush=True)
    return samples, states, restores, metrics


def verify(player, out, matrix):
    out.mkdir(parents=True)
    projects = {mode: prepare(out/mode, mode == 'full', mode == 'audit')
                for mode in ['full', 'scheduled', 'audit', 'missing']}
    # No physics body on the final bin. The corresponding picker must stay put.
    scene = out/'missing/Scenes/main.judas'
    prefix, last = scene.read_text().split('object 131 "Market bin"')
    scene.write_text(prefix + 'object 131 "Market bin"' + last.split('  body static planar')[0] +
                     'end' + last.split('\nend', 1)[1])
    report = dict(player=sha(player), script=sha(out/'scheduled/Assets/game.js'), runs={})
    for index, (api, size) in enumerate(matrix):
        folder = out / (api+'-'+size)
        folder.mkdir()
        results = report['runs'][folder.name] = {}

        def run(name, mode, commands=route, steps=frames, **opts):
            rows, states, restores, results[name] = play(player, projects[mode], folder, name,
                                                        api, size, commands, steps, **opts)
            return rows, states, restores

        full, _, _ = run('full', 'full', present=True)
        normal, _, _ = run('scheduled', 'scheduled', present=True)
        assert list(normal) == list(range(12, frames+1, 12)) and normal == full
        assert normal[60][0:2] == (False, 32) and all(w[2] == 'wait' for w in normal[60][2])
        assert normal[108][0:2] == (True, 64) and all(w[3] == 2 for w in normal[108][2])
        assert all(abs(a[4]-b[4]) > .4 for a, b in zip(normal[60][2], normal[84][2]))
        control, states, _ = run('audit', 'audit', capture=True)
        assert control == normal and set(states) == (set(normal) | set(range(80, frames+1)))
        assert all(len(s['workers']) == 32 and all(0 <= t-w['last'] <= 3 and
                   w['brain']['selected']['action'] == w['action'] for w in s['workers'])
                   for t, s in states.items())
        results['audit']['maxStateBytes'] = max(len(json.dumps(s, separators=(',', ':'))) for s in states.values())
        assert results['audit']['maxStateBytes'] < 65536
        saved, saved_states, _ = run('save', 'audit', route+f'TAP K {81+index}\nWAIT_SERVICES save 12000 87\n', 91)
        assert saved[72] == normal[72] and saved_states[72] == states[72]
        slot, = (folder/'data').rglob('orchard.save')
        digest = sha(slot)
        cold, resumed, (restored,) = run('cold', 'audit', 'TAP L 3\nWAIT_SERVICES save 12000 6\n', 75)
        cut = restored['tick']
        assert 80 <= cut <= 86 and sha(slot) == digest
        assert restored == states[cut] == saved_states[cut]
        for t in range(cut+1, frames+1):
            assert resumed[t] == states[t], (folder, t)
            if t in normal:
                assert cold[t] == normal[t], (folder, t)
        results['cold'].update(cut=cut, save=digest, exactStates=frames-cut+1)
        missing, _, _ = run('missing', 'missing', 'TAP F 14\n', 60)
        assert missing[60][1] == 31 and missing[60][2][31][:4] == [0, True, 'wait', 0]
        (out/'results.json').write_text(json.dumps(report, indent=2)+'\n')
    print('Orchard controls and cold continuations passed')


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('build', type=Path)
    parser.add_argument('out', type=Path)
    parser.add_argument('--quick', action='store_true')
    args = parser.parse_args()
    matrix = [(a, s) for a in ('opengl', 'vulkan') for s in ('1280x720', '1920x1080')]
    verify(args.build.resolve()/'judas', args.out.resolve(), matrix[:1] if args.quick else matrix)
