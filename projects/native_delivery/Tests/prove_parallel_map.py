"""Development workload for exported, pure numeric map dispatch in fixedUpdate."""
import json
import os
import statistics
from pathlib import Path
import re
import shutil
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace

import compiled_replay as replay
from compiled_matrix import REPO, digest
from player_trace import require, rows
from prove_browser import play, probes


def check(build, launcher, evidence):
    evidence.mkdir()
    with TemporaryDirectory(dir=evidence) as tmp:
        work = Path(tmp)
        game = work / 'Lab'
        shutil.copytree(REPO / 'projects/browser_player_lab', game, ignore=shutil.ignore_patterns('Saves', '.cache'))
        motor = game / 'Assets/motor.js'
        # An authored speed limiter. The closest obstacle along
        # the track controls the motor's speed, including after restore.
        source = motor.read_text().replace('this.entity=entity;', '''
    this.obstacles=Array.from({length:4096},(_,i)=>i*.125);
    this.entity=entity;''').replace('    let velocity=motor.velocity;', '''
    const z=pose.position.z;
    const clearance=Math.min(...this.obstacles.map(x=>Math.hypot(x+z,1+Math.sin(x+z))));
    const speed=Math.min(this.properties.speed,1+clearance);
    let velocity=motor.velocity;''').replace('mul(direction,this.properties.speed)', 'mul(direction,speed)')
        motor.write_text(source)
        args = SimpleNamespace(build=build, project=next(game.glob('*.judasproj')), launcher=launcher,
                               graphics='vulkan', profile_depth=None, timing_from=60)
        package = work / 'Impact'
        replay.export('native', package, evidence, args)
        entry = work / launcher.name
        shutil.copy2(launcher, entry)
        for mode in ('0', '1'):
            os.environ.update(JUDAS_PARALLEL_MAP=mode, JUDAS_TRACE_MAP='1')
            result = play(evidence, entry)
            if mode == '0':
                reference = result
            for name in ('start', 'load'):
                trace = (result / (name + '.trace')).read_text()
                counts = re.findall(r'JudasJS map\] rows=4096 workers=(\d+)', trace)
                require(bool(sum(map(int, counts))) == (mode == '1'), 'worker dispatch mismatch ' + mode)
                a, b = reference / (name + '.log'), result / (name + '.log')
                require(rows(a) == rows(b) and probes(a) == probes(b), 'changed trajectory or script state')
            for name in ('first.png', 'third.png', 'loaded.png', 'reset.png'):
                require(digest(reference / name) == digest(result / name), 'changed image ' + name)
        print('PASS worker dispatch, save, restore, reset and images')
        del os.environ['JUDAS_TRACE_MAP']
        for width, height in ((1280, 720), (1920, 1080)):
            args.size = f'{width}x{height}'
            args.route = work / 'route.txt'
            args.route.write_text(f'''FRAMES 300
FRAME_SECONDS 0.016666667
ENTITY 13
EXPECT_VIEWPORT {width} {height} 4
AXIS move_y 1 5 200
ACTION jump 1 90 91
PRESENT_ALL
''')
            args.profile_depth, args.timing_from = None, 60
            for trial, mode in enumerate('0110'):
                os.environ['JUDAS_PARALLEL_MAP'] = mode
                out = evidence / f'{height}-{trial}-{mode}'
                out.mkdir()
                obs = replay.launch('native', package, out, args)
                obs['workload'] = json.loads((out / 'workload.json').read_text())['frames']
                require(any(-3.9 < json.loads(line.split('PLAYER_PROBE ')[1])['velocity']['z'] < -2
                            for line in obs['messages'] if 'PLAYER_PROBE ' in line), 'speed limiter never engaged')
                if not trial:
                    control = obs
                require(obs == control, 'changed timing run gameplay')
        args.profile_depth, args.timing_from = 4, None
        for trial, mode in enumerate('1001'):
            os.environ['JUDAS_PARALLEL_MAP'] = mode
            out = evidence / f'profile-{trial}-{mode}'
            out.mkdir()
            obs = replay.launch('native', package, out, args)
            require(obs['samples'] == control['samples'] and obs['messages'] == control['messages'],
                    'changed profiled gameplay')
            frames = json.loads((out / 'profile.json').read_text())['frames']
            times = [s['inclusive_ns'] / 1000 for f in frames for s in f['scopes']
                     if s['thread'] == f['main_thread'] and s['name'] == 'JavaScript fixedUpdate']
            require(len(times) >= 100, 'missing fixed callbacks')
            print('fixedUpdate median us', mode, statistics.median(times))


if __name__ == '__main__':
    check(*(Path(p).resolve() for p in sys.argv[1:]))
