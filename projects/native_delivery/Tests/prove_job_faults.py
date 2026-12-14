"""Exercise callback fault isolation through real mixed and native exports."""
from pathlib import Path
from tempfile import TemporaryDirectory
import json
import shutil
import subprocess
import sys

from compiled_matrix import HERE, REPO, digest
from player_trace import require, run_trace
from prove_authored import make_fixture


PLAYER = """
import {console,input} from 'judas';
let count=0,peer;
export default class {
    constructor() {
        this.id=++count;
        if (this.id===2) peer=this;
        if (this.id===1) {
            let ticks=0;
            this.uiUpdate=()=>{
                if (++ticks!==2) return;
                // The peer already missed this phase once. Install a getter
                // mid-phase, then remove it before a third invocation.
                Object.defineProperty(peer,'uiUpdate',{configurable:true,get(){
                    console.log('RESOLVE '+this.id);
                    return function(){
                        console.log('SCHEDULE '+this.id+' '+ticks);
                        delete this.uiUpdate;
                    };
                }});
            };
        }
    }
    update() {
        const action=input.pressed('jump')?1:input.pressed('move_forward')?2:input.pressed('strafe_left')?3:0;
        if (!action||(this.id!==4&&action!==this.id)) return;
        const leak=()=>console.log('LEAK '+this.id);
        if (this.id===1) {
            queueMicrotask(()=>{throw new Error('intentional job failure');});
            queueMicrotask(leak);
        } else if (this.id===2) {
            const loop=()=>queueMicrotask(loop);
            queueMicrotask(loop);
        } else if (this.id===3) {
            queueMicrotask(leak);
            return Promise.resolve(1);
        } else {
            Promise.reject(4).catch(id=>console.log('RECOVER '+id+' '+this.id));
        }
    }
    fixedUpdate() {
        if (this.id===4&&!this.recorded) console.log('ALIVE '+this.id);
        this.recorded=true;
    }
}
"""


def fixture(folder):
    project = make_fixture(folder)
    (folder / 'Assets/player.js').write_text(PLAYER)
    (folder / 'Assets/motor.js').write_text("export const metadata = {suite:'jobs'};\n")
    path = folder / 'Scenes/main.judas'
    text = path.read_text()
    before, rest = text.split('  scripts 1\n')
    slot, after = rest.split('  position ', 1)
    slots = ''.join(slot.replace('script.0.', f'script.{i}.').replace('.id 1\n', f'.id {i+1}\n')
                    for i in range(4))
    path.write_text(before + '  scripts 4\n' + slots + '  position ' + after)
    return project


def verify(out):
    log = (out / 'faults.log').read_text()
    trace = (out / 'faults.trace').read_text()
    require('LEAK' not in log, 'job ran after slot fault')
    callbacks = [s for s in log.splitlines() if s.startswith(('JS: RESOLVE ', 'JS: SCHEDULE '))]
    require(callbacks == ['JS: RESOLVE 2', 'JS: SCHEDULE 2 2'] * 4, f'wrong live dispatch {callbacks}')
    require([s for s in log.splitlines() if s.startswith('JS: ') and s not in callbacks] ==
            ['JS: ALIVE 4', 'JS: RECOVER 4 4'] * 3 + ['JS: ALIVE 4'], 'healthy slot did not recover across reload')
    faults = [line for line in trace.splitlines() if 'script asset=' in line]
    require(len(faults) == 3, str(faults))
    for slot, phase, message in [(1, 'microtask', 'intentional job failure'),
                                 (2, 'microtask', 'microtask budget exceeded'),
                                 (3, 'update', 'async gameplay callbacks are unsupported')]:
        require(sum(f'slot={slot} {phase}:' in line and message in line for line in faults) == 1, str(faults))


def compare(build, launcher, scratch, evidence):
    evidence.mkdir(parents=True, exist_ok=False)
    with TemporaryDirectory(dir=scratch, prefix='job-faults-') as tmp:
        work = Path(tmp)
        project = fixture(work / 'Jobs')
        for mode in ('native', 'mixed'):
            stage = work / mode
            stage.mkdir()
            start = stage / 'PlayVulkan.sh'
            shutil.copy2(launcher, start)
            package = stage / 'Impact'
            out = evidence / mode
            out.mkdir()
            with (out / 'build.log').open('w') as log:
                subprocess.run([build / 'judas_export', '--' + mode, project, package], cwd=REPO, check=True,
                               stdout=log, stderr=subprocess.STDOUT, timeout=600)
                if mode == 'native':
                    subprocess.run([sys.executable, HERE / 'audit_link.py', '--desktop', build, package / 'judas'],
                                   check=True, timeout=120, stdout=log, stderr=subprocess.STDOUT)
            hashes = dict(launcher=digest(start), player=digest(package / 'judas'),
                          source=digest(package / 'Assets/player.js'))
            require(hashes['launcher'] == digest(launcher), 'launcher changed during staging')
            require(hashes['source'] == digest(project.parent / 'Assets/player.js'), 'script changed during export')
            (out / 'identity.json').write_text(json.dumps(hashes, indent=2) + '\n')
            run_trace(start, out, None if mode == 'native' else evidence / 'native', 'faults', 13, 41,
                      """ACTION jump 1 2 3
EXPECT_SCRIPT_FAULT 2 11 13 1 microtask "intentional job failure"
RELOAD_SCENE 10
ACTION move_forward 1 14 15
EXPECT_SCRIPT_FAULT 14 23 13 2 microtask "microtask budget exceeded"
RELOAD_SCENE 22
ACTION strafe_left 1 26 27
EXPECT_SCRIPT_FAULT 26 35 13 3 update "async gameplay callbacks are unsupported"
RELOAD_SCENE 34
""")
            verify(out)
            print('PASS', mode, 'uncaught job, recursion limit, invalid callback return, healthy peer and reload')


if __name__ == '__main__':
    if len(sys.argv) != 5:
        raise SystemExit('usage: prove_job_faults.py BUILD LAUNCHER SCRATCH EVIDENCE')
    compare(*(Path(arg).resolve() for arg in sys.argv[1:]))
