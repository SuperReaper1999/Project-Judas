"""Compare independent language examples in compiled and QuickJS desktop exports.

Every exported test function runs once per scene load. Keep module helpers in
files whose names begin with an underscore. All test scripts live outside the
bundled project inventory and are staged only in a disposable project copy.
"""
from argparse import ArgumentParser
from collections import Counter
from pathlib import Path
from tempfile import TemporaryDirectory
import hashlib
import json
import re
import shutil
import subprocess
import sys

from compiled_matrix import HERE, REPO, digest
from player_trace import require, run_trace
from prove_authored import make_fixture


def game(folder, selected=()):
    project = make_fixture(folder)
    scripts = folder / 'Assets'
    (scripts / 'motor.js').write_text('export const metadata = {suite: "language"};\n')
    imports = ["import {console} from 'judas';"]
    calls = []
    names = []
    for i, source in enumerate(sorted((REPO / 'tests/compiled_language').glob('*.js'))):
        if selected and source.stem not in selected and not source.name.startswith('_'):
            continue
        dest = scripts / source.name
        require(not dest.exists(), 'script collides with fixture ' + dest.name)
        shutil.copyfile(source, dest)
        asset_id = hashlib.sha256(dest.name.encode()).hexdigest()[:32]
        (scripts / (dest.name + '.judasmeta')).write_text(
            f'JudasAssetMeta 1\nid "{asset_id}"\ntype script\nsource "{dest.as_posix()}"\n')
        if source.name.startswith('_'):
            continue
        imports.append(f"import * as suite{i} from './{source.name}';")
        functions = re.findall(r'^export function (\w+)\(', source.read_text(), re.M)
        require(functions, f'no language examples in {source.name}')
        for name in functions:
            key = f'{source.stem}.{name}'
            names.append(key)
            calls.append(f"this.observations.push(check('{key}',suite{i}.{name}));")
    require(names and len(names) == len(set(names)), 'missing or duplicate examples')
    (scripts / 'player.js').write_text('\n'.join(imports) + """
function check(name, run) {
    try {
        const result = run();
        return ()=>console.log('EXAMPLE '+name+' '+JSON.stringify(result));
    } catch (e) {
        return ()=>console.log('EXCEPTION '+name+' '+e.name+' '+e.message);
    }
}
async function* delayed(ticket,events) {
    try {
        yield await ticket;
        events.push('unexpected resume');
    } finally { events.push('closed'); }
}
async function consume(ticket,events) {
    await using lease={async [Symbol.asyncDispose]() { events.push(await 'disposed'); }};
    for await (const item of delayed(ticket,events)) {
        events.push(item);
        break;
    }
}
function* timeline() {
    let total=0;
    for (let index=1;index<=6;index++) total+=yield [index,total];
    return total;
}
export default class {
    constructor() {
        this.events=['construct'];
        queueMicrotask(()=>this.events.push('ready'));
    }
    start() {
        this.events.push('start');
        this.deferred=Promise.withResolvers();
        this.deferred.promise.then(value=>this.events.push(value));
        this.asyncTrace=['started'];
        consume(this.deferred.promise,this.asyncTrace).then(()=>this.asyncTrace.push('finished'));
        this.observations=[];
        this.stream=timeline();
        this.index=0;
""" + '\n'.join(calls) + """
    }
    fixedUpdate() {
        if (this.index===0) {
            // Observe results after start's microtasks have drained.
            for (const report of this.observations) report();
            this.observations=[];
            this.asyncTrace.push('first tick');
            this.deferred.resolve('resolved');
            this.events.push('tick');
        }
        if (this.index===1) {
            console.log('CHECKPOINT '+JSON.stringify(this.events));
            console.log('ASYNC_TRACE '+JSON.stringify(this.asyncTrace));
        }
        if (this.index<=6) {
            const step=this.stream.next(this.index++);
            console.log('TIMELINE '+JSON.stringify([step.value,step.done]));
        }
    }
}
""")
    return project, names


def observations(stage, log, names):
    results = []
    lines = log.read_text().splitlines()
    jobs = [json.loads(line.split(' ', 2)[2]) for line in lines if line.startswith('JS: CHECKPOINT ')]
    require(jobs == [['construct', 'ready', 'start', 'tick', 'resolved']] * 2, f'{stage} job lifetime {jobs}')
    traces = [json.loads(line.split(' ', 2)[2]) for line in lines if line.startswith('JS: ASYNC_TRACE ')]
    require(traces == [['started', 'first tick', 'resolved', 'closed', 'disposed', 'finished']] * 2,
            f'{stage} async generator did not resume and close on the expected tick {traces}')
    timeline = [json.loads(line.split(' ', 2)[2]) for line in lines if line.startswith('JS: TIMELINE ')]
    expected = [[[i, i*(i-1)//2], False] for i in range(1, 7)] + [[21, True]]
    require(timeline == expected * 2, f'{stage} unexpected generator lifetime {timeline}')
    for line in lines:
        if line.startswith('JS: EXAMPLE '):
            _, _, name, value = line.split(' ', 3)
            json.loads(value)
            results.append((name, value))
        elif line.startswith('JS: EXCEPTION '):
            results.append((line.split(' ', 3)[2], line))
    require([key for key, _ in results] == names * 2, f'{stage} missing examples or duplicate lifecycle callbacks')
    require(results[:len(names)] == results[len(names):], f'{stage} reload changed results')
    values = dict(results)
    if 'jobs.ordering' in values:
        require(json.loads(values['jobs.ordering']) == ['start', 'executor', 'end', 3, 'job', 'second', 6, 'nested'],
                f'{stage} missing or misordered microtasks')
    return values


def compare(args):
    args.evidence.mkdir(parents=True, exist_ok=False)
    with TemporaryDirectory(dir=args.scratch, prefix='language-') as tmp:
        work = Path(tmp)
        project, names = game(work / 'Example Game', args.module)
        results = {}
        for mode in ('native', 'mixed'):
            stage = work / mode
            stage.mkdir()
            package = stage / 'Impact'
            launcher = stage / 'PlayVulkan.sh'
            shutil.copy2(args.launcher, launcher)
            out = args.evidence / mode
            out.mkdir()
            with (out / 'build.log').open('w') as log:
                command = [args.build / 'judas_export', '--' + mode, project, package]
                subprocess.run(command, cwd=REPO, check=True, timeout=1500, stdout=log, stderr=subprocess.STDOUT)
                if mode == 'native':
                    subprocess.run([sys.executable, HERE / 'audit_link.py', '--desktop', args.build, package / 'judas'],
                                   check=True, timeout=120, stdout=log, stderr=subprocess.STDOUT)
            files = [package / 'judas', *sorted(package.rglob('*.js'))]
            hashes = {str(p.relative_to(package)): digest(p) for p in files}
            (out / 'identity.json').write_text(json.dumps(hashes, indent=2) + '\n')
            reference = args.evidence / 'native' if mode == 'mixed' else None
            run_trace(launcher, out, reference, 'examples', 13, 36,
                      'RELOAD_SCENE 15\nWAIT_SERVICES scene 30000 15\n')
            require('script asset=' not in (out / 'examples.trace').read_text(), f'{mode} script fault')
            results[mode] = observations(mode, out / 'examples.log', names)
            if reference:
                baseline = json.loads((reference / 'identity.json').read_text())
                require(baseline['judas'] != hashes['judas'], 'same example player used twice')
                require({k:v for k,v in baseline.items() if k != 'judas'} ==
                        {k:v for k,v in hashes.items() if k != 'judas'}, 'mismatched example scripts')
        contracts = json.loads((REPO / 'tests/compiled_language/migration_expectations.json').read_text())
        errors = checked = 0
        for name in names:
            a, b = (results[k][name] for k in ('native', 'mixed'))
            if name in contracts:
                checked += 1
                outputs = {mode: json.dumps(value, separators=(',', ':')) for mode, value in contracts[name].items()}
                if a == outputs['native'] and b == outputs['mixed']:
                    continue
                print(f'FAIL {name} expected {outputs}\n  native {a}\n  QuickJS {b}')
                errors += 1
            elif a != b or a.startswith('JS: EXCEPTION '):
                print(f'FAIL {name}\n  native {a}\n  QuickJS {b}')
                errors += 1
        require(errors == 0, f'{errors} of {len(names)} examples failed')
        if not args.module:
            require(checked == len(contracts), 'incomplete migration contract coverage')
        summary = dict(examples=len(names), matched=len(names)-checked, sceneLoads=2,
                       selectedModules=args.module, modules=Counter(n.split('.')[0] for n in names),
                       separateContracts=sorted(set(contracts) & set(names)),
                       players=dict(native=baseline['judas'], quickjs=hashes['judas']))
        (args.evidence / 'summary.json').write_text(json.dumps(summary,indent=2,sort_keys=True)+'\n')
        print(f'PASS {checked} separate native and QuickJS migration contracts')
        print(f'PASS {len(names)} language examples, each before and after scene reload, with matching gameplay')


if __name__ == '__main__':
    parser = ArgumentParser(description=__doc__)
    for field in ('build', 'launcher', 'scratch', 'evidence'):
        parser.add_argument(field, type=lambda s: Path(s).resolve())
    parser.add_argument('--module', action='append', default=[], help='run just this test module stem (repeatable)')
    compare(parser.parse_args())
