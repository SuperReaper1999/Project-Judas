// Independently replay the repository's generated async programs in Node.
// Never import source from the report or from a user-supplied replay file.
import {readFileSync} from 'node:fs';
import {createHash} from 'node:crypto';
import assert from 'node:assert/strict';
import {program} from '../tests/GeneratedPrograms.mjs';

const digest=value=>createHash('sha256').update(value).digest('hex');
const generator=digest(readFileSync(new URL('../tests/GeneratedPrograms.mjs',import.meta.url)));
if (process.argv.length<3) throw Error('Pass async differential reports created with --observations');
if (typeof Promise.withResolvers!=='function'||typeof SuppressedError!=='function')
    throw Error('Use Node 24 or later with explicit resource management support');

let count=0;
const unique=new Set();
for (const file of process.argv.slice(2)) {
    const report=JSON.parse(readFileSync(file,'utf8'));
    assert.equal(report.suite,'async');
    assert.equal(report.generator,generator,'generator changed since capture');
    assert.ok(Number.isInteger(report.seed)&&report.seed>=0&&report.seed<=0xffffffff);
    assert.ok(Number.isInteger(report.start)&&report.start>=0&&report.start<=0x7fffffff);
    assert.ok(Number.isInteger(report.count)&&report.count>0&&report.count<=100000);
    assert.equal(report.completed,report.count,'incomplete run');
    assert.equal(report.observations?.length,report.count,'missing observations');
    for (const [offset,row] of report.observations.entries()) {
        const index=report.start+offset;
        const label=file+' index '+index;
        assert.equal(row.index,index,label);
        const {source}=program(report.seed,index,'async');
        assert.equal(row.sourceHash,digest(source),label+' input changed');
        const module=await import('data:text/javascript;base64,'+Buffer.from(source).toString('base64')+'#'+count);
        const output=module.run();
        await new Promise(done=>setImmediate(done));
        assert.equal(output.settled,true,label+' still pending in V8');
        const expected=JSON.parse(JSON.stringify(output));
        for (const runtime of ['reference','native'])
            assert.deepStrictEqual(JSON.parse(row[runtime]),expected,label+' '+runtime+' differs from V8');
        unique.add(row.sourceHash);
        ++count;
    }
}
console.log('PASS',count,'async observations,',unique.size,'distinct inputs, Node',process.version,'V8',process.versions.v8);

// A native correction can deliberately differ from the migration VM.
// Check the native side of each pinned pair independently of both players.
const fixtures=new URL('../tests/compiled_language/',import.meta.url);
const contracts=JSON.parse(readFileSync(new URL('async_expectations.json',fixtures)));
const checked=new Set();
for (const stem of ['async','async_iteration']) {
    const source=readFileSync(new URL(stem+'.js',fixtures));
    const functions=await import('data:text/javascript;base64,'+source.toString('base64'));
    for (const [name,fn] of Object.entries(functions)) {
        const key=stem+'.'+name;
        if (!Object.hasOwn(contracts,key)) continue;
        const output=fn();
        await new Promise(done=>setImmediate(done));
        assert.deepStrictEqual(JSON.parse(JSON.stringify(output)),contracts[key].native,key);
        checked.add(key);
    }
}
assert.equal(checked.size,Object.keys(contracts).length,'missing async example');
console.log('PASS',checked.size,'native cleanup expectations independently matched V8');
