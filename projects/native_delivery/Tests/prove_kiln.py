"""Stage the kiln example, then check real full-world saves in separate player processes."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
from collections import Counter

HERE = Path(__file__).resolve().parent
CUTS = {'shape': 7, 'fire': 23, 'done': 47}
# Each invalid batch has a separate owner. Inject only in the fresh world,
# so a cold load exercises the unmodified Kiln.restore and fixedUpdate.
BAD = [
    ('recipe', "s.recipe = 'other'"),
    ('version', 's.version = 2'),
    ('phase', "s.phase = 'unknown'"),
    ('remaining', 's.remaining = 0'),
    ('remaining', 's.remaining = 17'),
    ('remaining', 's.remaining = 1.5'),
    ('remaining', "s.remaining = '1'"),
    ('remaining', "s.phase = 'done'; s.cups = 1"),
    ('inventory', 's.cups = 1'),
    ('shape', 's.extra = true'),
    ('shape', 'delete s.clay'),
]


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def same(left, right):
    # Distinguish bool from int when checking decoded JSON.
    return json.dumps(left, sort_keys=True) == json.dumps(right, sort_keys=True)


def stage(build, root):
    game = root / 'source'
    assets = game / 'Assets'
    assets.mkdir(parents=True)
    (game / 'Scenes').mkdir()
    project = game / 'Kiln.judasproj'
    project.write_text('''JudasProject 1
name "Cup workshop"
startup-scene "Scenes/Kiln.judas"
assets-dir "Assets"
scenes-dir "Scenes"
saves-dir "Saves"
save-identity "58786fbc47b44391b17dd00780928c743188f48304b442cc804c458a2eea7b19"
''')
    shutil.copyfile(HERE / 'kiln/kiln.js', assets / 'kiln.js')
    cases = '\n'.join(f"        if (this.owner === '{i}') {{ {code}; }}"
                      for i, (_, code) in enumerate(BAD, 2))
    (assets / 'invalid.js').write_text("""import Kiln from './kiln.js';
export default class Invalid extends Kiln {
    start() {
        super.start();
        this.running = false;
        const s = this.state;
""" + cases + '\n    }\n}\n')
    ids = ['f147db7910d4478bb60ec21675c23476', 'c4b9112792714d609f896b4f7308be5a']
    for name, asset in zip(('kiln', 'invalid'), ids):
        (assets / f'{name}.js.judasmeta').write_text(
            f'JudasAssetMeta 1\nid "{asset}"\ntype script\nsource "Assets/{name}.js"\n')
    scene = f'''JudasScene 3
settings
  name "Kiln"
  world-origin 0 0 0
  sun-direction 0.35 0.85 0.4
  sun-color 3 2.95 2.85
  ambient 0.35 0.42 0.52
  background-color 0.076 0.126 0.185
  linear-rendering true
  exposure 1
  fidelity-policy none
  next-id {len(BAD)+2}
end
'''
    for owner in range(1, len(BAD)+2):
        scene += f'''object {owner} "Kiln {owner}"
  scripts 1
  script.0.id 1
  script.0.asset "{ids[0] if owner == 1 else ids[1]}"
  script.0.enabled true
  script.0.properties "{{}}"
  position 0 0 0
  rotation 1 0 0 0
  scale 1 1 1
end
'''
    (game / 'Scenes/Kiln.judas').write_text(scene)
    package = root / 'package'
    subprocess.run([build / 'judas_export', project, package], check=True, timeout=1500)
    subprocess.run([sys.executable, HERE / 'audit_link.py', '--desktop', build, package / 'judas'],
                   check=True, timeout=120)
    package.rename(root / 'moved')
    shutil.copyfile(__file__, root / 'prove_kiln.py')


def run(root, mode, build=None):
    out = root / mode
    out.mkdir()
    if mode == 'host':
        command = [build / 'judas', root / 'source/Kiln.judasproj']
    else:
        command = [root / 'moved/judas']

    def launch(name, commands, frames):
        script = out / (name + '.txt')
        script.write_text(f'FRAMES {frames}\nFRAME_SECONDS 0.016666667\nENTITY 1\n' + commands)
        env = dict(os.environ, XDG_DATA_HOME=str(out / 'user'), JUDAS_TEST_SCRIPT=str(script),
                   JUDAS_WINDOW_SIZE='640x360', JUDAS_TRACE_SCRIPT_STATE='1', JUDAS_TRACE_FIXED='1')
        log = out / (name + '.log')
        trace = out / (name + '.trace')
        with log.open('w') as stream, trace.open('w') as err:
            subprocess.run(command, cwd=command[0].parent, env=env, stdout=stream,
                           stderr=err, check=True, timeout=180)
        lines = log.read_text().splitlines()
        data = [json.loads(line.removeprefix('JudasJSSample ')) for line in trace.read_text().splitlines()
                if line.startswith('JudasJSSample ')]
        errors = Counter(line for line in lines if 'Kiln rejected ' in line)
        expected = Counter(f'JS: Kiln rejected {i} {reason}' for i, (reason, _) in enumerate(BAD, 2))
        require(errors == (expected if name != 'control' else Counter()),
                f'{name} wrong rejections {errors}')
        return [[(d['phase'], d['state']) for d in data if d.get('owner') == owner and d.get('slot') == 1]
                for owner in range(1, len(BAD)+2)]

    control = launch('control', ''.join(f'SAVE_SLOT test-{phase} {n}\nWAIT_SERVICES save 30000 {n}\n'
                                        for phase, n in CUTS.items()), 56)
    require(len(control[0]) == 57, f'expected start and 56 ticks, got {len(control[0])} callbacks')
    for tick, (callback, state) in enumerate(control[0]):
        expected = dict(recipe='kiln.cup', version=1.0, clay=1.0, cups=float(tick >= 40),
                        phase='shape' if tick < 16 else 'fire' if tick < 40 else 'done',
                        remaining=float(16-tick if tick < 16 else max(0, 40-tick)))
        require(callback == ('fixedUpdate' if tick else 'start') and same(state, expected),
                f'control tick {tick}: {callback} {state}')
    for phase, frame in CUTS.items():
        loaded = launch(phase, f'LOAD_SLOT test-{phase} 0\nWAIT_SERVICES save 30000 0\n', 56-frame)
        for owner, records in enumerate(loaded, 1):
            # Frame zero starts a disposable world before the load boundary.
            require(same(records[:2], control[owner-1][:2]), f'{phase} unexpected startup {owner}')
            after = records[2:]
            require(len(after) == 56-frame and after[0][0] == 'restore' and
                    all(kind == 'fixedUpdate' for kind, _ in after[1:]),
                    f'{phase} owner {owner} lifecycle')
            if owner == 1:
                require(after[0][1]['phase'] == phase, f'wrong checkpoint {after[0]}')
                require(same(after[0][1], control[0][frame+1][1]), f'{phase} wrong restore tick {after[0]}')
                suffix = control[0][frame+2:]
                require(same(after[1:], suffix),
                        f'{phase} divergent continuation {len(after)} vs {len(suffix)}')
                print(mode, phase, after[0][1], '=>', after[-1][1], flush=True)
            else:
                require(all(same(s, control[owner-1][0][1]) for _, s in after),
                        f'{phase} invalid batch {owner} mutated')
    print('PASS', mode, 'three cold loads, one cup,', len(BAD), 'invalid batches per load')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--build', type=Path, help='stage and check host, omit to run moved export')
    args = parser.parse_args()
    root = args.root.resolve()
    if args.build:
        root.mkdir()
        build = args.build.resolve(strict=True)
        stage(build, root)
        run(root, 'host', build)
    else:
        run(root, 'standalone')
