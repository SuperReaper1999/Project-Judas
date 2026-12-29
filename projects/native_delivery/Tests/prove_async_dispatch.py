"""Run against a relocated Linux SDK. Pass a separate copy of the Browser Player Lab fixture."""
import os
from pathlib import Path
import shutil
import subprocess
import sys

PLAYER = """
import {console,input} from 'judas';
export default class {
    constructor({restored}) {
        this.state={score:0};
        this.loaded=restored;
    }
    start() {
        if (this.loaded) throw new Error('unexpected restart');
        queueAsyncTask(async ()=>{
            this.state.score=await 41;
            this.bonus=await Promise.resolve(1);
        });
    }
    restore() {
        if (!this.loaded || this.state.score!==41) throw new Error('missing saved score');
        queueAsyncTask(async ()=>{ this.bonus=await 2; });
    }
    uiUpdate() {
        if (!this.seen) {
            this.seen=true;
            console.log('DISPATCH '+(this.loaded?'restore':'start')+' '+(this.state.score+this.bonus));
        }
    }
    update() {
        if (input.pressed('jump')) {
            queueAsyncTask(async ()=>{ await 1; throw new Error('first dispatch failed'); });
            queueAsyncTask(async ()=>{ throw new Error('second dispatch failed'); });
        }
        if (input.pressed('move_forward'))
            queueAsyncTask(async ()=>{ await new Promise(()=>{}); });
    }
}
"""


def prove(sdk, fixture, work):
    work.mkdir(parents=True, exist_ok=False)
    game = work / 'game'
    shutil.copytree(fixture, game, ignore=shutil.ignore_patterns("Saves", ".cache"))
    manifest = game / 'Browser_Player_Lab.judasproj'
    script = game / 'Assets/player.js'
    env = dict(os.environ, XDG_DATA_HOME=str(work / 'user'), SDL_AUDIODRIVER='dummy')

    def run(name, args, route=None):
        if route:
            path = work / (name + '.test')
            path.write_text('FRAMES 12\nFRAME_SECONDS 0.016666667\nENTITY 13\n' + route)
            env['JUDAS_TEST_SCRIPT'] = str(path)
        with (work / (name + '.log')).open('w') as log:
            result = subprocess.run(args, cwd=work, env=env, stdout=log, stderr=subprocess.STDOUT,
                                    timeout=240)
        return result.returncode, (work / (name + '.log')).read_text(errors='replace')

    check = [sdk / 'judas_script_check', manifest]
    script.write_text("const bad=await Promise.resolve(1);\n" + PLAYER)
    code, log = run('negative', check)
    if not code or 'top-level await is unsupported' not in log:
        raise RuntimeError('expected a top-level await diagnostic')
    script.write_text(PLAYER)
    package = work / 'export'
    if run('check', check)[0] or run('export', [sdk / 'judas_export', manifest, package])[0]:
        raise RuntimeError('check or export failed')
    for mode, args in [('host', [sdk / 'judas', manifest]),
                       ('player', [package / 'judas', package / 'game.judasproj'])]:
        env['XDG_DATA_HOME'] = str(work / mode)
        for case, route, expected in [
            ('save', 'SAVE_SLOT test-dispatch 5\nWAIT_SERVICES save 30000 5\n', ['start 42']),
            ('load', 'LOAD_SLOT test-dispatch 0\nWAIT_SERVICES save 30000 0\n', ['start 42', 'restore 43']),
            ('reject', 'ACTION jump 1 2 3\nEXPECT_SCRIPT_FAULT 2 12 13 1 microtask "first dispatch failed"\n',
             ['start 42']),
            ('pending', 'ACTION move_forward 1 2 3\nEXPECT_SCRIPT_FAULT 2 12 13 1 microtask '
                        '"queueAsyncTask did not settle at checkpoint"\n', ['start 42']),
        ]:
            name = mode + '-' + case
            code, log = run(name, args, route)
            rows = [line.removeprefix('JS: DISPATCH ') for line in log.splitlines()
                    if line.startswith('JS: DISPATCH ')]
            if code or rows != expected:
                raise RuntimeError(f'{name}: exit {code}, events {rows}, see {name}.log')
            print('PASS', name, rows, flush=True)


if __name__ == '__main__':
    if len(sys.argv) != 4:
        raise SystemExit('usage: prove_async_dispatch.py SDK BROWSER_PLAYER_LAB NEW_WORK_DIRECTORY')
    prove(*(Path(arg).resolve() for arg in sys.argv[1:]))
