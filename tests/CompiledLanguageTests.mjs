// Host-only checks run before the engine is built. Runtime behaviour and
// package identity belong to projects/native_delivery/Tests/prove_language.py.
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {compileExamples,compileLibrary,compileStandardLibrary} from '../scripts/native_objects.mjs';

const root=fileURLToPath(new URL('../',import.meta.url));
const folder=path.join(root,'tests/compiled_language');
const files=fs.readdirSync(folder).filter(file=>file.endsWith('.js')).sort().map(file=>path.join(folder,file));
assert.ok(files.length);
const {source,modules}=compileExamples(files);
assert.equal(files.length,modules.length);
for (const input of [compileLibrary(),compileStandardLibrary(),source]) {
    execFileSync(process.env.CXX||'c++',['-std=c++17','-Isrc','-x','c++','-fsyntax-only','-'],
        {cwd:root,input,stdio:['pipe','inherit','inherit']});
}
console.log('PASS generated C++ for engine library and',files.length,'independent project files');

const temp=fs.mkdtempSync(path.join(os.tmpdir(),'judas-diagnostics-'));
try {
    const file=path.join(temp,'unattached.js');
    const diagnostic=(statement,why)=>{
        fs.writeFileSync(file,'// example\n'+statement+'\n');
        assert.throws(()=>compileExamples([...files,file]),error=>{
            assert.match(error.message,/unattached\.js:2:\d+: native-only:/);
            assert.match(error.message,why);
            return true;
        });
    };
    diagnostic("import {missing} from './no-such-file.js';",/unregistered module/);
    diagnostic('export const huge=0x1'+'0'.repeat(1024)+'n;',/BigInt literal exceeds 4096 bits/);
    diagnostic('export function leak(){using a=null;a=null;}',/assignment to constant a/);
    diagnostic('export function leak(){using a;}',/missing using initializer/);
    diagnostic('export function leak(){using {x}={};}',/using requires an identifier|unexpected|unsupported/);
    diagnostic('export function leak(x){switch(x){case 0: using a=null;}}',/wrap using in a lexical block/);
    diagnostic('await using pending=someResource();',/asynchronous disposal/);
    diagnostic('export function* bad(){const n=0;yield n;n=3;}',/assignment to constant n/);
    diagnostic('export function* invalid(){yield missingName;}',/unknown binding missingName/);
    diagnostic('export async function* unsupported(){yield 1;}',/asynchronous functions/);
    diagnostic('export function pattern() { return /key/gg; }',/invalid regular expression/);
    diagnostic('export function sets() { return /[a]/v; }',/unsupported regular expression flags/);
    diagnostic('export {ghost};',/unbound export ghost/);
    diagnostic('export const a=0; export {a};',/duplicate export a/);
    diagnostic('export function bad() { break; }',/no enclosing target/);
    diagnostic('export function bad() { start: { continue start; } }',/must name a loop/);
    diagnostic('export function bad() { const [a,...b,c] = []; }',/rest must be last/);
    diagnostic("export function bad() { eval('1'); }",/unknown binding eval/);
    diagnostic("import {world} from 'judas'; world.noSuchMethod();",/unknown engine member/);
    diagnostic("export {loop} from './unattached.js';",/unresolved or ambiguous export loop/);
    const other=path.join(temp,'other.js'), bridge=path.join(temp,'bridge.js');
    fs.writeFileSync(other,'export const collision = 1;\n');
    fs.writeFileSync(bridge,"export * from './other.js'; export * from './unattached.js';\n");
    fs.writeFileSync(file,"export const collision = 2;\nimport {collision as wrong} from './bridge.js';\n");
    assert.throws(()=>compileExamples([file,other,bridge]),/unattached\.js:2:\d+: native-only: .*unambiguous export collision/);
    console.log('PASS source diagnostics for invalid bindings, control flow, calls and module graphs');
} finally {
    fs.rmSync(temp,{recursive:true,force:true});
}
