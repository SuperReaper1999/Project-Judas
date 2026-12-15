#!/usr/bin/env node
// Linux validation only. Emit real C++ through the fixed export path, pass a
// private batch to the comparison executable, then discard all build products.
// The seed and the reduced source are enough to replay a difference.
import fs from 'node:fs';
import path from 'node:path';
import {execFileSync} from 'node:child_process';
import {createHash} from 'node:crypto';
import {fileURLToPath} from 'node:url';
import {parseArgs} from 'node:util';
import {compileExamples} from './native_objects.mjs';
import {loadTypeScript} from './typescript_tooling.mjs';
import {program,wrap} from '../tests/GeneratedPrograms.mjs';

const root=fileURLToPath(new URL('../',import.meta.url)),ts=loadTypeScript();
const {values:options,positionals}=parseArgs({allowPositionals:true,options:{
    suite:{type:'string',default:'core'},
    seed:{type:'string',default:'43439'},start:{type:'string',default:'0'},count:{type:'string',default:'2048'},
    batch:{type:'string',default:'64'},shrink:{type:'string',default:'3'},report:{type:'string'},
    replay:{type:'string'},'self-test':{type:'boolean'},observations:{type:'boolean'}
}});
const suites=Object.keys(JSON.parse(fs.readFileSync(path.join(root,'tests/GeneratedSuites.json'),'utf8')));
if (positionals.length!==1)
    throw Error('Usage: node scripts/compiled_differential.mjs <judas_compiled_check> [--suite '+suites.join('|')+' --seed N --start N --count N --batch N --shrink N --report file [--observations] --replay case.js --self-test]');
const {suite}=options;
if (!suites.includes(suite)) throw Error('unknown --suite');
const check=fs.realpathSync(positionals[0]);
const compiler=process.env.CXX||'c++';
function number(key,min,max) {
    const n=Number(options[key]);
    if (!Number.isInteger(n)||n<min||n>max) throw Error('invalid --'+key);
    return n;
}
const seed=number('seed',0,0xffffffff),start=number('start',0,0x7fffffff);
const count=options.replay?1:number('count',1,100000),batch=number('batch',1,256);
const budget=number('shrink',0,32), report=options.report&&path.resolve(options.report);
if (options.observations&&!report) throw Error('--observations requires --report');
const replay=options.replay&&fs.readFileSync(options.replay,'utf8');
const digest=x=>createHash('sha256').update(x).digest('hex');
// Record the emitter used to build the private comparison library. The
// checker executable itself can be reused across emitter-only edits.
const emitter=createHash('sha256');
for (const file of fs.readdirSync(path.join(root,'scripts')).sort()) {
    if (/^(native_.*|typescript_tooling|compiled_differential)\.mjs$/.test(file))
        emitter.update(file+'\0').update(fs.readFileSync(path.join(root,'scripts',file)));
}
const emitterHash=emitter.digest('hex');
const cwd=process.cwd();
const cache=path.join(root,'.cache');
fs.mkdirSync(cache,{recursive:true});
process.umask(0o077);
const scratch=fs.mkdtempSync(path.join(cache,'differential-'));
let builds=0;
function emit(cases) {
    const files=cases.map((entry,i)=>{
        const file='case-'+i+'.js';
        fs.writeFileSync(file,entry.source);
        return file;
    });
    return compileExamples(files).source;
}

// The bundled VM rejects the proxy's successful value-only definition
// *after* forwarding it. ECMA-262 [[DefineOwnProperty]] only disallows
// explicitly setting writable to false here. Both must actually update the
// array, with the same order of traps and conversions. A throw alone fails.
function forwardedWrite(input,reference,native) {
    const items=[input.first,5,6,'@undefined'].slice(0,input.length);
    const events=[['get','length'],['define','length',['value']],'size','size'];
    const expected=status=>JSON.stringify(JSON.stringify([status,items,events]));
    return reference===expected('TypeError')&&native===expected(true);
}

function compare(cases,mutant=false,stats=null,observations=null,separate=null) {
    const library=path.join(scratch,'cases.so');
    let source=emit(cases);
    if (mutant) {
        // Change the emitted string token regardless of how the compiler
        // constructs a value. The reference source in the module table
        // has escaped quotes and must retain @probe. Keep the byte length.
        const changed=source.replaceAll('"@probe"','"@wrong"');
        if (changed===source&&cases.some(c=>c.source.includes('"@probe"')))
            throw Error('no emitted probe literal to mutate');
        source=changed;
    }
    source+='\nextern "C" __attribute__((visibility("default"))) const std::vector<JudasCompiled::Module> &generatedCases() {\n  return JudasCompiled::projectModules();\n}\n';
    ++builds;
    execFileSync(compiler,['-std=c++17','-O0','-g0','-fno-fast-math','-ffp-contract=off',
        '-fPIC','-shared','-fvisibility=hidden','-fvisibility-inlines-hidden','-I'+path.join(root,'src'),
        '-x','c++','-','-o',library],{input:source,timeout:180000,stdio:['pipe','ignore','pipe']});
    fs.chmodSync(library,0o500);
    const fd=fs.openSync(library,'r');
    fs.unlinkSync(library);
    let rows;
    try {
        rows=execFileSync(check,['--generated'],{encoding:'utf8',stdio:['ignore','pipe','pipe',fd],
            timeout:30000,maxBuffer:8*1024*1024}).trimEnd().split('\n');
    } finally { fs.closeSync(fd); }
    if (rows.length!==cases.length) throw Error('incomplete differential batch');
    return rows.map((row,i)=>{
        const pair=row.split('\t');
        if (pair.length!==2) throw Error('missing comparison result for '+cases[i].index);
        const [reference,native]=pair;
        if (cases[i].mustSettle&&reference===native&&JSON.parse(reference)?.settled!==true)
            throw Error('both runtimes left a pending result for '+cases[i].index);
        if (observations) observations.push({index:cases[i].index,sourceHash:digest(cases[i].source),reference,native});
        if (cases[i].forwarded) {
            if (!forwardedWrite(cases[i].forwarded,reference,native))
                return {...cases[i],reference,native};
            separate?.push({index:cases[i].index,family:cases[i].family,sourceHash:digest(cases[i].source),
                            input:cases[i].forwarded,reference,native});
            return null;
        }
        if (cases[i].propertyKeyOrder) {
            const {marker}=cases[i].propertyKeyOrder;
            // Both still throw for a null receiver. Native must convert
            // the key first for each method; QuickJS only does it for hasOwnProperty.
            const expect=items=>JSON.stringify(JSON.stringify(items));
            if (reference!==expect([marker,'TypeError','TypeError',false])||
                native!==expect([marker,'TypeError',marker,'TypeError',false]))
                return {...cases[i],reference,native};
            separate?.push({index:cases[i].index,family:cases[i].family,sourceHash:digest(cases[i].source),
                            input:cases[i].propertyKeyOrder,reference,native});
            return null;
        }
        if (stats) {
            const out=JSON.parse(reference);
            if (typeof out==='string'&&out.startsWith('throw:')) {
                const key=cases[i].family+'/'+out.slice(6);
                stats[key]=(stats[key]||0)+1;
            }
        }
        return reference===native?null:{...cases[i],reference,native};
    }).filter(Boolean);
}

// Delta debugging at syntactic boundaries. Do not remove the comparison
// adapter or edit loop guards: a new syntax error, timeout or both runtimes
// throwing the same error is never a successful reduction.
function variants(source) {
    const file=ts.createSourceFile('reduce.js',source,ts.ScriptTarget.Latest,true,ts.ScriptKind.JS);
    const exercise=file.statements.find(s=>ts.isFunctionDeclaration(s)&&s.name?.text==='exercise');
    if (!exercise?.body) return [];
    const results=new Set();
    function replace(node,text) {
        if (text.length>=node.getWidth()) return;
        results.add(source.slice(0,node.getStart())+text+source.slice(node.end));
    }
    function visit(node) {
        if (ts.isIterationStatement(node,false)) {
            if (ts.isBlock(node.parent)) replace(node,'');
            return;
        }
        if (ts.isBlock(node.parent)&&(ts.isVariableStatement(node)||ts.isExpressionStatement(node)))
            replace(node,'');
        if (ts.isArrayLiteralExpression(node)&&node.elements.length>1) {
            for (const e of node.elements) if (!ts.isOmittedExpression(e))
                replace(node,'['+e.getText()+']');
        }
        if (ts.isBinaryExpression(node)&&!ts.isAssignmentExpression(node)) {
            replace(node,node.left.getText());
            replace(node,node.right.getText());
        }
        if (ts.isCallExpression(node)||ts.isNumericLiteral(node)||ts.isStringLiteral(node)||
            ts.isArrayLiteralExpression(node)||ts.isConditionalExpression(node)) replace(node,'0');
        ts.forEachChild(node,visit);
    }
    visit(exercise.body);
    const valid=[];
    for (const candidate of [...results].sort((a,b)=>a.length-b.length)) {
        try { emit([{source:candidate}]); }
        catch { continue; }
        valid.push({source:candidate});
        if (valid.length===32) break;
    }
    return valid;
}
// Refuse a smaller program that "reproduces" a value mismatch by
// introducing an unrelated exception. Retain both original outputs too.
function symptom(row) {
    function kind(output) {
        if (output.startsWith('<')) return output;
        const result=JSON.parse(output);
        return typeof result==='string'&&result.startsWith('throw:')?result:'value';
    }
    if (row.mustSettle) {
        const state=output=>output.startsWith('<')?output:JSON.parse(output)?.settled?'settled':'pending';
        return [state(row.reference),state(row.native)].join('/');
    }
    return [kind(row.reference),kind(row.native)].join('/');
}
function reduce(entry,mutant=false) {
    let best=entry;
    for (let step=0;step<8;++step) {
        const smaller=variants(best.source);
        if (entry.mustSettle) for (const candidate of smaller) candidate.mustSettle=true;
        if (!smaller.length) break;
        let failure;
        try {
            failure=compare(smaller,mutant).find(row=>symptom(row)===symptom(entry));
        } catch (error) {
            // A reduction is optional. Don't lose the original discrepancy if
            // a candidate fails to compile or exceeds an execution limit.
            return {source:best.source,reference:best.reference,native:best.native,
                interrupted:String(error.message).slice(0,512)};
        }
        if (!failure) break;
        best=failure;
    }
    return {source:best.source,reference:best.reference,native:best.native};
}

// Compilation errors and process faults don't produce comparison rows.
// Bisect these separately, trying a known-good program first so that a
// missing compiler or broken test executable isn't blamed on a random input.
function isolate(cases,error) {
    const describe=error=>String(error.message).slice(0,4096);
    const result={start:cases[0].index,size:cases.length,message:describe(error)};
    try { compare([{source:wrap("return 0;")}]); }
    catch (control) { return {...result,controlError:describe(control)}; }
    while (cases.length>1) {
        const middle=Math.floor(cases.length/2);
        let failed=null;
        for (const half of [cases.slice(0,middle),cases.slice(middle)]) {
            try { compare(half); }
            catch (e) { failed=half;error=e;break; }
        }
        if (!failed) return {...result,batchOnly:{start:cases[0].index,size:cases.length}};
        cases=failed;
    }
    return {...result,isolated:cases[0],singleError:describe(error)};
}

function run() {
    const record={suite,seed,start,count,batch,check:digest(fs.readFileSync(check)),
        compiler:execFileSync(compiler,['--version'],{encoding:'utf8'}).split('\n')[0],
        generator:digest(fs.readFileSync(path.join(root,'tests/GeneratedPrograms.mjs'))),emitter:emitterHash,
        families:{},exceptions:{},completed:0,unique:0,failures:[],separateContracts:[],reduced:0};
    if (options.observations) record.observations=[];
    const sources=new Set(),before=performance.now();
    const save=()=>{
        record.builds=builds;
        record.seconds=+(0.001*(performance.now()-before)).toFixed(3);
        if (report) {
            fs.mkdirSync(path.dirname(report),{recursive:true});
            fs.writeFileSync(report,JSON.stringify(record,null,2)+'\n');
        }
    };
    if (options['self-test']) {
        if (suite==='async') {
            const probe={index:-3,mustSettle:true,source:'export function run(){return {settled:false};}'};
            let caught=false;
            try { compare([probe]); }
            catch (error) { if (!String(error).includes('both runtimes left a pending result')) throw error; caught=true; }
            if (!caught) throw Error('two pending jobs passed the comparison');
            record.unsettledControl=probe.index;
            console.log('PASS both runtimes must finish an asynchronous probe');
        }
        const control={index:-1,source:wrap('const noise=[4,5,6]; return [noise.length,"@probe"];')};
        if (compare([control]).length) throw Error('unaltered control disagrees');
        const [changed]=compare([control],true);
        if (!changed) throw Error('differential check missed a deliberate mutation');
        const small=reduce(changed,true);
        if (small.source.length>=control.source.length||!small.native.includes('@wrong')||
            !small.reference.includes('@probe')||compare([small]).length)
            throw Error('mutation was not isolated and verified');
        record.negativeControl={bytesBefore:control.source.length,bytesAfter:small.source.length,...small};
        console.log('PASS deliberate native mutation found, reduced and verified against unmodified code');
        const bad={index:-2,source:'export function run( {'};
        const inputs=[control,bad,control,control];
        let probe;
        try { compare(inputs); } catch (error) { probe=isolate(inputs,error); }
        if (probe?.isolated!==bad) throw Error('failed to isolate invalid program');
        record.compileControl=probe.isolated.index;
        console.log('PASS isolated deliberate compiler rejection in a four-script batch');
    }
    for (let i=0;i<count;i+=batch) {
        const tests=Array.from({length:Math.min(count-i,batch)},(_,j)=>replay!==undefined?
            {index:start,family:'replay',source:replay,mustSettle:suite==='async'}:program(seed,start+i+j,suite));
        for (const test of tests) {
            sources.add(digest(test.source));
            record.families[test.family]=(record.families[test.family]||0)+1;
        }
        let failures;
        try { failures=compare(tests,false,record.exceptions,record.observations,record.separateContracts); }
        catch (error) {
            record.interrupted=isolate(tests,error);
            save();
            if (record.interrupted.isolated)
                console.error('INTERRUPTED suite',suite,'seed',seed,'index',record.interrupted.isolated.index,
                    record.interrupted.isolated.source);
            throw error;
        }
        record.completed+=tests.length;
        record.unique=sources.size;
        record.failures.push(...failures);
        save();
        console.log('Compared',record.completed,'of',count,'scripts | unexpected differences',record.failures.length,
                    '| separate contracts',record.separateContracts.length);
    }
    for (const failure of record.failures.slice(0,budget)) {
        // Reducing a pinned case could remove the required side effect.
        failure.reduced=(failure.forwarded||failure.propertyKeyOrder)?{source:failure.source,reference:failure.reference,native:failure.native}:reduce(failure);
        if (failure.reduced.source.length<failure.source.length) ++record.reduced;
        save();
        console.error('MISMATCH suite',suite,'seed',seed,'index',failure.index,failure.family,
            'QuickJS',failure.reduced.reference,'native',failure.reduced.native,'\n'+failure.reduced.source);
    }
    save();
    console.log(record.failures.length?'FAIL':'PASS',record.completed,'compared,',record.unique,'distinct,',
        record.failures.length,'unexpected differences,',record.separateContracts.length,'separate contracts,',
        record.reduced,'reduced in',record.seconds,'s');
    if (record.failures.length) process.exitCode=1;
}
try {
    process.chdir(scratch);
    run();
} catch (error) {
    console.error(String(error.stack||error).slice(0,4096));
    process.exitCode=2;
} finally {
    process.chdir(cwd);
    fs.rmSync(scratch,{recursive:true,force:true});
}
