// Host-only checks run before the engine is built. Runtime behaviour and
// package identity belong to projects/native_delivery/Tests/prove_language.py.
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {compileBindingProbes,compileExamples,compileLibrary,compilePlay,compileStandardLibrary} from '../scripts/native_objects.mjs';
import './RestoreWarningTests.mjs';

const root=fileURLToPath(new URL('../',import.meta.url));
const folder=path.join(root,'tests/compiled_language');
const files=fs.readdirSync(folder).filter(file=>file.endsWith('.js')).sort().map(file=>path.join(folder,file));
assert.ok(files.length);
const {source,modules}=compileExamples(files);
assert.equal(files.length,modules.length);
assert.doesNotMatch(source,/DebugActivation|debug\.point\(|scripting\/compiled\/Debug\.h|debug\.raised\(/);
// A guard miss must always have an ordinary compiled body to execute.
const functions=path.join(folder,'activations.js');
const closures=compileExamples([functions]).source;
assert.match(closures,/captureConstants\(c\.function\(\w+,frame,"project"/);
assert.doesNotMatch(closures,/captureConstants\(c\.function\(\w+,frame,"variable"/);
const [debugClosures]=compilePlay([{id:'6'.repeat(32),path:'activations.js',source:fs.readFileSync(functions,'utf8')}]);
assert.doesNotMatch(debugClosures,/captureConstants\(/);
const numericFile=path.join(folder,'numeric.js');
const numerical=compileExamples([numericFile]).source;
assert.match(numerical,/NumericBuffer n0;/);
assert.match(numerical,/NumericCell n\d+f0/);
const recordFile=path.join(folder,'record_math.js');
const arithmetic=compileExamples([recordFile]).source;
assert.match(arithmetic,/helperCode\(/);
assert.match(arithmetic,/numericRecord\(/);
assert.match(arithmetic,/guardNumericSpread\(/);
assert.match(arithmetic,/numericField\(args\[0\],/);
const [debugArithmetic]=compilePlay([{id:'8'.repeat(32),path:'record_math.js',source:fs.readFileSync(recordFile,'utf8')}]);
assert.doesNotMatch(debugArithmetic,/helperCode\(|numericRecord\(|guardNumericSpread\(/);
// integrate and nearest only. Neither the neighbour read nor the
// loop-carried accumulator in rowScores is independent.
assert.equal(numerical.match(/numericRows\(budget,/g)?.length,2);
// Conditional getter reads cannot be charged as unconditional snapshots.
assert.equal(numerical.match(/positionMap\(c,budget,/g)?.length,1);
assert.equal(numerical.match(/velocityBatch\(c,/g)?.length,1);
assert.match(numerical,/numericMap\(c,budget,/);
assert.match(numerical,/n1\.commit\(\)/);
assert.match(numerical,/c\.mathCall\(/);
const [debugNumerical]=compilePlay([{id:'7'.repeat(32),path:'numeric.js',source:fs.readFileSync(numericFile,'utf8')}]);
assert.doesNotMatch(debugNumerical,/NumericBudget/);
const [debugModule]=compilePlay([{id:'1'.repeat(32),path:'game.js',source:
    'export function test(x){const y=x+1;\n debugger; return y;}'}]);
assert.match(debugModule,/DebugActivation debug\(c,"game.js","test"/);
assert.match(debugModule,/debug\.point\(frame,\w+,2,2,true\)/);
assert.match(debugModule,/\{"y",0,\d+\}/);
execFileSync(process.env.CXX||'c++',['-std=c++17','-Isrc','-x','c++','-fsyntax-only','-'],
    {cwd:root,input:debugModule,stdio:['pipe','inherit','inherit']});
console.log('PASS authored debug positions and lexical slots are source-host only');
const wrappers=compileLibrary(),intrinsics=compileStandardLibrary();
assert.match(wrappers,/static constexpr FunctionSource .*lib_source\+/);
assert.doesNotMatch(intrinsics,/static constexpr FunctionSource /);
assert.doesNotMatch(wrappers+intrinsics,/DebugActivation|debug\.point\(/);
for (const input of [wrappers,intrinsics,source]) {
    execFileSync(process.env.CXX||'c++',['-std=c++17','-Isrc','-x','c++','-fsyntax-only','-'],
        {cwd:root,input,stdio:['pipe','inherit','inherit']});
}
console.log('PASS generated C++ for engine library and',files.length,'independent project files');

// Play keys use the complete generated module. Reordering independent
// registrations is cheap, but a changed star re-export must invalidate its
// consumer even if that consumer's source text did not change.
{
    const asset=(path,source,n)=>({path,source,id:n.toString().padStart(32,'0')});
    const base=asset('base.js','export const score=1;',1);
    const star=asset('star.js',"export * from './base.js';",2);
    const other=asset('spare.js','export const spare=0;',3);
    // A consumer must not embed an offset from the producer's frame.
    const user=asset('user.js',"import {score} from './star.js'; export function read(){return score;}",4);
    const move=asset('base.js','const padding=0; export let score=2;',1);
    const consumer=compilePlay([base,star,user])[2];
    assert.match(consumer,/c\.readImport\(slot\(frame,1,\d+\),"base\.js","score",true\)/);
    assert.equal(compilePlay([move,star,user])[2],consumer);
    const initial=compilePlay([base,star,other]);
    assert.deepEqual(compilePlay([other,star,base]),initial.slice().reverse());
    assert.deepEqual(compilePlay([base,star]),initial.slice(0,2));
    const edit=compilePlay([{...base,source:'export const score=2;'},star,other]);
    assert.notEqual(initial[0],edit[0]);
    assert.deepEqual(initial.slice(1),edit.slice(1));
    const api=compilePlay([{...base,source:base.source+' export const speed=1;'},star,other]);
    assert.notEqual(initial[1],api[1]);
    assert.equal(initial[2],api[2]);
    assert.throws(()=>compilePlay([star]),/star.js:1:.*unregistered module/);
    assert.throws(()=>compilePlay([base,base]),/invalid or oversized/);
    assert.notEqual(compilePlay([{...base,id:other.id}])[0],initial[0]);
    assert.notEqual(compilePlay([{...base,path:'new.js'}])[0],initial[0]);
    console.log('PASS native Play registration order, removals, identity and star re-exports');
}

// A script cannot grant itself authority by copying probe paths or metadata.
for (const standaloneMod of [false,true]) {
    for (const field of ['.__judas', '["__judas"]']) {
        const forged={id:'7'.repeat(32),path:'Assets/raw-owner.js',bindingProbe:true,
                      source:"export function leak(){return globalThis"+field+"('bad');}"};
        assert.throws(()=>compilePlay([forged],standaloneMod),/private engine global/);
    }
}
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
    for (const field of ['invalid !','optional?','typed: number'])
        diagnostic('export default class { '+field+' }',/TypeScript field annotations/);
    diagnostic("globalThis.__judas('bad');",/private engine global/);
    assert.throws(()=>compileBindingProbes([file]),/test fixture directory/);
    diagnostic("((globalThis)).__judas('bad');",/private engine global/);
    diagnostic("globalThis['__judas']('bad');",/private engine global/);
    diagnostic("import {missing} from './no-such-file.js';",/unregistered module/);
    diagnostic('export const huge=0x1'+'0'.repeat(1024)+'n;',/BigInt literal exceeds 4096 bits/);
    diagnostic('export function leak(){using a=null;a=null;}',/assignment to constant a/);
    diagnostic('export function leak(){using a;}',/missing using initializer/);
    diagnostic('export function leak(){using {x}={};}',/using requires an identifier|unexpected|unsupported/);
    diagnostic('export function leak(x){switch(x){case 0: using a=null;}}',/wrap using in a lexical block/);
    diagnostic('await using pending=someResource();',/asynchronous disposal/);
    diagnostic('class Bad { #x; #x(){} }',/duplicate private name #x/);
    diagnostic('class Bad { get #x(){return 1;} static set #x(v){} }',/duplicate private name #x/);
    diagnostic('class Bad { #x; run(){delete this.#x;} }',/cannot delete a private member/);
    diagnostic('function bad(x){delete (x);}',/cannot delete an unqualified identifier/);
    diagnostic('class Bad { *run(){yield this.#missing;} }',/unknown binding #missing/);
    diagnostic('class Bad { ok(o){return #missing in o;} }',/unknown binding #missing/);
    diagnostic('class Bad { #x; run(){return #x;} }',/private names require a receiver|unexpected/i);
    diagnostic('export function* bad(){const n=0;yield n;n=3;}',/assignment to constant n/);
    diagnostic('export function* invalid(){yield missingName;}',/unknown binding missingName/);
    diagnostic('export const pending = await Promise.resolve(1);',/top-level await is unsupported.*async helper/);
    diagnostic('export async function* invalid(){yield missingName;}',/unknown binding missingName/);
    diagnostic('export async function invalid(){for await (const n of []) n=2;}',/assignment to constant n/);
    diagnostic('export async function invalid(){await using a=null;a=null;}',/assignment to constant a/);
    diagnostic('export default class {async fixedUpdate(){await 1;}}',/asynchronous gameplay callbacks/);
    for (const phase of ['start','restore'])
        diagnostic('export default class {async '+phase+'(){await 1;}}',/asynchronous gameplay callbacks/);
    diagnostic('export async function bad(){const x=1;await x;x=2;}',/assignment to constant x/);
    diagnostic('export async function bad(){return await missingName;}',/unknown binding missingName/);
    diagnostic('export function leak(p){return __promiseState(p);}',/unknown binding __promiseState/);
    diagnostic('export function pattern() { return /key/gg; }',/invalid regular expression/);
    diagnostic('export function sets() { return /[a]/uv; }',/invalid regular expression/);
    diagnostic('export function behind() { return /(?<=(a+))\\k<missing>/u; }',/invalid regular expression/);
    diagnostic('export function names() { return /(?<id>a)(?<id>b)/; }',/duplicate group name/);
    diagnostic('export function mixed() { return /(?i-i:a)/; }',/invalid modifier/);
    diagnostic('export function space() {return /\\p{WSpace}/u;}',/unknown Unicode property/);
    diagnostic('export function pair() {return /!!/v;}',/reserved Unicode sets punctuation/);
    diagnostic('export function dash() {return /a-b/v;}',/reserved Unicode sets punctuation/);
    diagnostic('export function deep() {return /'+'('.repeat(64)+'x'+')'.repeat(64)+'/;}',/nesting limit/);
    diagnostic('export function escape() { return /\\A/u; }',/invalid regular expression/);
    diagnostic('export function sets() { return /[^\\q{ab}]/v; }',/invalid regular expression/);
    diagnostic('export {ghost};',/unbound export ghost/);
    diagnostic('export const a=0; export {a};',/duplicate export a/);
    diagnostic('export function bad() { break; }',/no enclosing target/);
    diagnostic('export function bad() { start: { continue start; } }',/must name a loop/);
    diagnostic('export function bad() { const [a,...b,c] = []; }',/rest must be last/);
    diagnostic("export function bad() { eval('1'); }",/eval is unsupported.*statically imported/);
    diagnostic("export function bad(text) { const run = eval; return run(text); }",/eval is unsupported.*statically imported/);
    diagnostic("export function bad(text) { return globalThis.eval(text); }",/dynamic code generation/);
    // A game may choose a named, compiled rule and call its own eval method.
    fs.writeFileSync(file, "const rules = new Map([['ready', flags => flags.has('ready')]]);\n" +
        "export const signals = { eval(id, flags) { return rules.get(id)?.(flags) ?? false; } };\n" +
        "export function eligible(id, flags) { return signals.eval(id, flags); }");
    assert.doesNotThrow(()=>compileExamples([file]));
    diagnostic("export function bad() { return import('./other.js'); }",/dynamic import.*static import/);
    diagnostic("export const url = import.meta.url;",/import.meta is unsupported.*asset paths/);
    diagnostic("export const body = new Function('return 1');",/dynamic code generation.*declared function/);
    diagnostic("import {world} from 'judas'; world.noSuchMethod();",/unknown engine member/);
    diagnostic("import {world} from 'judas'; world.bind(null);",/unknown engine member world.bind/);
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
