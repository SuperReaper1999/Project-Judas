"""Export a native print shop, then run each save/load route in a fresh process."""
import argparse
from collections import Counter
import os
from pathlib import Path
import shutil
import subprocess
import sys

from player_trace import require, same, samples

HERE = Path(__file__).resolve().parent
# Inject malformed plain data only during new-game setup. Every loaded instance
# executes the original restore(), cancel() and fixedUpdate() methods.
BAD = [
    ('duplicate ticket', 's.second.id = 1'),
    ('ticket shape', 'delete s.second.due'),
    ('batch shape', 'delete s.first'),
    ('stale batch', 's.version = 2'),
    ('stale batch', "s.owner = '1'"),
    ('stale ticket', 's.first.due = 7'),
    ('unknown operation', "s.first.op = 'other'"),
    ('ticket phase', 's.tick = 6'),
    ('ticket phase', "s.second.status = 'printed'"),
    ('inventory', "s.first.status = 'cancelled'"),
    ('clock', 's.tick = 0.5'),
    ('clock', "s.tick = 7; s.first.status = 'cancelled'; s.second.status = 'cancelled'; s.sheets = 2"),
    ('ticket shape', 's.second.extra = true'),
]


def stage(build, root):
    lab = HERE.parents[1] / 'browser_player_lab'
    game = root / 'author'
    assets = game / 'Assets'
    assets.mkdir(parents=True)
    (game / 'Scenes').mkdir()
    project = game / 'Shop.judasproj'
    lab_project = (lab / 'Browser_Player_Lab.judasproj').read_text().splitlines()
    controls = next(line for line in lab_project if line.startswith('input-map '))
    project.write_text(f'''JudasProject 1
name "Print shop"
startup-scene "Scenes/main.judas"
assets-dir "Assets"
scenes-dir "Scenes"
saves-dir "Saves"
save-identity "08a953e16e70421fa397518be927b5e24a5ad5441d774cc5956c89c262a5795b"
{controls}
''')
    shutil.copyfile(HERE / 'print_shop/orders.js', assets / 'orders.js')
    cases = '\n'.join(f"        if (this.owner === '{i}') {{ {code}; }}"
                      for i, (_, code) in enumerate(BAD, 2))
    (assets / 'probe.js').write_text("""import PrintShop from './orders.js';
import {input, console} from 'judas';
export default class Probe extends PrintShop {
    start() {
        super.start();
        if (this.owner === '1') return;
        this.ready = false;
        const s = this.state;
""" + cases + """
    }
    update() {
        if (input.pressed('jump')) {
            const pending = this.owner === '1' && this.state.second.status === 'pending';
            const first = this.cancel(1);
            const second = this.cancel(2);
            const again = this.cancel(2);
            if (first || again || second !== pending)
                throw new Error('bad cancellation ' + this.owner);
            if (second) console.log('Cancelled second ticket');
        }
        if (this.owner !== '1') return;
        if (input.pressed('move_forward'))
            queueAsyncTask(async () => { await new Promise(() => {}); });
        if (input.pressed('move_backward')) this.state.live = Promise.resolve(1);
    }
}
""")
    for name, asset in [('orders', '39ba95db401646b9959df72f3ea57342'),
                        ('probe', 'f5a73562ff7749e28b7675ed5edf32c1')]:
        (assets / f'{name}.js.judasmeta').write_text(
            f'JudasAssetMeta 1\nid "{asset}"\ntype script\nsource "Assets/{name}.js"\n')
    scene = (lab / 'Scenes/main.judas').read_text().split('  next-id ', 1)[0]
    scene += f'  next-id {len(BAD)+2}\nend\n'
    for i in range(1, len(BAD)+2):
        scene += f'''object {i} "Press {i}"
  scripts 1
  script.0.id 1
  script.0.asset "f5a73562ff7749e28b7675ed5edf32c1"
  script.0.enabled true
  script.0.properties "{{}}"
  position 0 0 0
  rotation 1 0 0 0
  scale 1 1 1
end
'''
    (game / 'Scenes/main.judas').write_text(scene)
    package = root / 'package'
    subprocess.run([build / 'judas_export', project, package], timeout=900, check=True)
    subprocess.run([sys.executable, HERE / 'audit_link.py', '--desktop', build, package / 'judas'],
                   timeout=120, check=True)
    package.rename(root / 'moved')
    game.rename(root / 'hidden')
    require(not project.exists(), 'author project still available')
    for file in ('prove_print_shop.py', 'player_trace.py'):
        shutil.copyfile(HERE / file, root / file)


def checkpoint(op, name, frame):
    return f'{op}_SLOT test-{name} {frame}\nWAIT_SERVICES save 30000 {frame}\n'


def expected(tick, cancelled=False):
    def ticket(i):
        status = 'cancelled' if cancelled and i == 2 else 'printed' if tick >= i*6 else 'pending'
        return dict(id=float(i), op='print.label', due=float(i*6), status=status)
    return dict(version=1.0, owner='1', tick=float(tick), sheets=float(cancelled),
                prints=float((tick >= 6) + (tick >= 12)), first=ticket(1), second=ticket(2))


def prove(root):
    player = root / 'moved/judas'
    rejections = Counter(f'JS: PrintShop rejected {i} {reason}' for i, (reason, _) in enumerate(BAD, 2))

    def launch(name, frames, route, loaded=False, failure=None):
        script = root / (name + '.txt')
        script.write_text(f'FRAMES {frames}\nFRAME_SECONDS 0.016666667\nENTITY 1\n' + route)
        env = dict(os.environ, LC_ALL='C', XDG_DATA_HOME=str(root / 'user'),
                   PATH=str(root / 'no-tools'), JUDAS_TEST_SCRIPT=str(script),
                   JUDAS_WINDOW_SIZE='640x360', JUDAS_TRACE_SCRIPT_STATE='1')
        env.pop('JUDAS_ENGINE_ROOT', None)
        log, trace = root / (name + '.log'), root / (name + '.trace')
        with log.open('w') as out, trace.open('w') as err:
            run = subprocess.run([player], cwd=player.parent, env=env, stdout=out, stderr=err,
                                 timeout=90, check=failure is None)
        if failure:
            require(run.returncode == 1 and trace.read_text().splitlines()[-1] == '[TestHarness] ' + failure,
                    f'{name} expected only {failure}, see {trace}')
        lines = log.read_text().splitlines()
        errors = Counter(line for line in lines if line.startswith('JS: PrintShop rejected '))
        require(errors == (rejections if loaded else Counter()), f'{name} rejections {errors}')
        require(lines.count('JS: Cancelled second ticket') == int(name == 'cancel'), name)
        data = samples(trace)
        records = [[(d['phase'], d['state']) for d in data if d.get('owner') == i and d.get('slot') == 1]
                   for i in range(1, len(BAD)+2)]
        if loaded:
            for i, rows in enumerate(records, 1):
                phases = ['start', 'fixedUpdate', 'restore'] + ['fixedUpdate'] * (frames-1)
                require([p for p, _ in rows] == phases, f'{name} lifecycle {i}')
                if i > 1:
                    require(all(same(s, rows[0][1]) for _, s in rows), f'{name} mutated reject {i}')
        return [s for _, s in records[0]]

    control = launch('control', 18, checkpoint('SAVE', 'mid', 7))
    require(same(control, [expected(min(t, 12)) for t in range(19)]), f'control {control}')
    for name, tick in [('mid', 8), ('done', 15)]:
        # Re-save the resumed world after completion, then load that generation.
        extra = checkpoint('SAVE', 'done', 7) if name == 'mid' else 'ACTION jump 1 2 3\n'
        rows = launch(name, 19-tick, checkpoint('LOAD', name, 0) + extra, True)
        require(same(rows, control[:2] + control[tick:]), f'{name} continuation {rows}')
        print('PASS', name, 'restore and every remaining tick', rows[2], '=>', rows[-1])

    cancel = launch('cancel', 10, checkpoint('LOAD', 'mid', 0) + 'ACTION jump 1 2 3\n' +
                    checkpoint('SAVE', 'cancel', 3), True)
    require(same(cancel, control[:2] + control[8:10] + [expected(9, True)]*8), f'cancel {cancel}')
    cold = launch('cancelled', 10, checkpoint('LOAD', 'cancel', 0) + 'ACTION jump 1 2 3\n', True)
    require(same(cold, control[:2] + [expected(9, True)]*10), f'cancelled {cold}')
    print('PASS cancel after load, one refund, cold reload', cold[-1])

    prefix = 'required script state capture failed: entity 1 slot 1: '
    # A zero-clock WAIT_SERVICES rejects *any* existing script fault. Let
    # regular frames pump the async identity read and require the exact
    # capture error and exit status, independent of when the worker finishes.
    launch('pending', 180, checkpoint('SAVE', 'pending', 0) +
           'ACTION move_forward 1 2 3\n'
           'EXPECT_SCRIPT_FAULT 2 180 1 1 microtask "queueAsyncTask did not settle at checkpoint"\n'
           'SAVE_SLOT test-pending 3\n',
           failure=prefix + 'slot faulted (see script diagnostics)')
    reason = 'this.state must be bounded plain JSON (exclude promises and live tasks)'
    launch('promise', 6, checkpoint('SAVE', 'promise', 0) +
           'ACTION move_backward 1 2 3\n' + checkpoint('SAVE', 'promise', 3) +
           f'EXPECT_BOUNDARY_ERROR 3 "{prefix}{reason}"\n')
    for name in ('pending', 'promise'):
        intact = launch(name + '-intact', 5, checkpoint('LOAD', name, 0), True)
        require(same(intact, control[:2] + control[1:6]), f'{name} replaced good save')
        print('PASS rejected overwrite and restored original', name)
    print('PASS', len(BAD), 'invalid batches inert on each of six loads')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--build', type=Path, help='stage only, omit to run the relocated player')
    args = parser.parse_args()
    root = args.root.resolve()
    if args.build:
        root.mkdir()
        stage(args.build.resolve(strict=True), root)
    else:
        prove(root)
