// Independently replay generated async, descriptor and receiver programs in Node.
// Never import source from the report or from a user-supplied replay file.
import {readFileSync} from 'node:fs';
import {createHash} from 'node:crypto';
import assert from 'node:assert/strict';
import {program} from '../tests/GeneratedPrograms.mjs';

const digest=value=>createHash('sha256').update(value).digest('hex');
const generator=digest(readFileSync(new URL('../tests/GeneratedPrograms.mjs',import.meta.url)));
if (process.argv.length<3) throw Error('Pass async, descriptor or receiver reports created with --observations');
if (typeof Promise.withResolvers!=='function'||typeof SuppressedError!=='function')
    throw Error('Use Node 24 or later with explicit resource management support');

let count=0,separate=0;
const unique=new Set();
for (const file of process.argv.slice(2)) {
    const report=JSON.parse(readFileSync(file,'utf8'));
    assert.ok(['async','descriptors','receivers'].includes(report.suite));
    assert.deepStrictEqual(report.failures,[],'failed differential comparisons');
    assert.equal(report.generator,generator,'generator changed since capture');
    assert.ok(Number.isInteger(report.seed)&&report.seed>=0&&report.seed<=0xffffffff);
    assert.ok(Number.isInteger(report.start)&&report.start>=0&&report.start<=0x7fffffff);
    assert.ok(Number.isInteger(report.count)&&report.count>0&&report.count<=100000);
    assert.equal(report.completed,report.count,'incomplete run');
    assert.equal(report.observations?.length,report.count,'missing observations');
    const pairs=report.separateContracts??[];
    let pinned=0;
    for (const [offset,row] of report.observations.entries()) {
        const index=report.start+offset;
        const label=file+' index '+index;
        assert.equal(row.index,index,label);
        const {source,forwarded,propertyKeyOrder}=program(report.seed,index,report.suite);
        assert.equal(row.sourceHash,digest(source),label+' input changed');
        const module=await import('data:text/javascript;base64,'+Buffer.from(source).toString('base64')+'#'+count);
        const output=module.run();
        await new Promise(done=>setImmediate(done));
        if (report.suite==='async') assert.equal(output.settled,true,label+' still pending in V8');
        const expected=JSON.parse(JSON.stringify(output));
        assert.deepStrictEqual(JSON.parse(row.native),expected,label+' native differs from V8');
        if (forwarded) {
            // The migration VM reports failure only after forwarding the
            // descriptor. It must still match V8 on every side effect.
            const pair=pairs[pinned++], result=JSON.parse(output);
            assert.equal(result[0],true);
            if (report.referenceEngine!=='v8') result[0]='TypeError';
            assert.equal(JSON.parse(row.reference),JSON.stringify(result),label+' unexpected VM result');
            assert.deepStrictEqual(pair,{...row,family:'proxyReceiver',input:forwarded},label+' missing paired evidence');
            ++separate;
        } else if (propertyKeyOrder) {
            // Both methods throw. QuickJS skips key conversion for propertyIsEnumerable.
            const {marker}=propertyKeyOrder;
            assert.equal(output,JSON.stringify([marker,'TypeError',marker,'TypeError',false]),label);
            assert.equal(JSON.parse(row.reference),report.referenceEngine==='v8'?output:
                JSON.stringify([marker,'TypeError','TypeError',false]),label);
            assert.deepStrictEqual(pairs[pinned++],{...row,family:'propertyKeyOrder',input:propertyKeyOrder},
                                   label+' missing paired evidence');
            ++separate;
        } else assert.deepStrictEqual(JSON.parse(row.reference),expected,label+' reference differs from V8');
        unique.add(row.sourceHash);
        ++count;
    }
    assert.equal(pinned,pairs.length,'unexpected separate contracts');
}
console.log('PASS',count,'native observations,',separate,'pinned contracts,',unique.size,'distinct inputs, Node',process.version,'V8',process.versions.v8);

// A native correction can deliberately differ from the migration VM.
// Check the native side of each pinned pair independently of both players.
const fixtures=new URL('../tests/compiled_language/',import.meta.url);
const contracts=JSON.parse(readFileSync(new URL('migration_expectations.json',fixtures)));
const examples=Object.entries(contracts);
assert.ok(examples.length,'empty migration expectations');
for (const [key,contract] of examples) {
    // Only local fixture modules, never paths or source from an observation report.
    const match=/^([a-zA-Z_][a-zA-Z_0-9]*)\.([a-zA-Z_$][a-zA-Z_$0-9]*)$/.exec(key);
    assert.ok(match,'invalid migration example '+key);
    const [,stem,name]=match;
    const source=readFileSync(new URL(stem+'.js',fixtures));
    const functions=await import('data:text/javascript;base64,'+source.toString('base64'));
    const fn=functions[name];
    assert.equal(typeof fn,'function','missing migration example '+key);
    const output=fn();
    await new Promise(done=>setImmediate(done));
    assert.deepStrictEqual(JSON.parse(JSON.stringify(output)),contract.native,key);
}
console.log('PASS',examples.length,'native migration expectations independently matched V8');
