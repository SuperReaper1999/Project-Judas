// Run with the workspace storage guard; no editor build or engine checkout on the target.
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {score} from './fixtures/native-workers/score.js';

const root = fileURLToPath(new URL('../',import.meta.url));
const cache = path.join(root,'.cache');
fs.mkdirSync(cache,{recursive:true});
const work = fs.mkdtempSync(path.join(cache,'native-workers-'));
const compiler = path.join(root,'scripts/compile_judasjs.mjs');
const fixture = path.join(root,'tests/fixtures/native-workers/score.js');
const generated = path.join(work,'worker_kernel.h');
const compile = input => execFileSync(process.execPath,[compiler,input,generated,'--worker-kernel'],{cwd:root,stdio:'pipe'});
try {
    compile(fixture);
    const normal = fs.readFileSync(generated,'utf8');
    assert.doesNotMatch(normal,/quickjs|JSContext|Motion|\.queries\(/);
    for (const [label,source,diagnostic] of [
        ['engine service',"import {world} from 'judas'; export function score(row) { return row[0]; }",
            /worker kernel needs one exported synchronous function/],
        ['module state','let shared=1; export function score(row) { return row[0]+shared; }',
            /worker kernel needs one exported synchronous function/],
        ['async','export async function score(row) { return row[0]; }',
            /worker kernel needs one exported synchronous function/],
        ['ambient RNG','export function score(row) { return Math.random()+row[0]; }',
            /outside numeric subset|unsupported|expected/],
        ['ambient state','export function score(row) { return globalThis.shared+row[0]; }',
            /outside numeric subset|unsupported|expected/]
    ]) {
        const bad=path.join(work,'bad.js');
        fs.writeFileSync(bad,source);
        assert.throws(()=>compile(bad),diagnostic,label);
        assert.equal(fs.readFileSync(generated,'utf8'),normal,label+' changed the last good output');
    }
    const executable = path.join(work,'worker-tests');
    execFileSync(process.env.CXX||'c++',['-std=c++17','-O2','-Wall','-Wextra','-pthread',
        '-ffp-contract=off','-I'+work,'-I'+path.join(root,'src'),
        path.join(root,'tests/NativeWorkerBatchTests.cpp'),
        path.join(root,'src/JobSystem.cpp'),path.join(root,'src/PerformanceProfiler.cpp'),
        '-o',executable],{cwd:root,stdio:'inherit'});
    const actual=execFileSync(executable,[],{cwd:root,encoding:'utf8',stdio:['ignore','pipe','inherit']})
        .trimEnd().split('\n').map(Number);
    const expected=Array.from({length:3072},(_,i)=>score(new Int32Array([i*953%1000003,1900+i%900,37+i%73,i])));
    assert.deepEqual(actual,expected,'generated native kernel differs from the original JS');
    console.log('PASS: 3072 ordered JS results, serial/worker parity, overlapping workers, immutable snapshots, atomic fault ordering, empty/oversize guards and 5 rejected kernels');
} finally {
    fs.rmSync(work,{recursive:true,force:true});
}
