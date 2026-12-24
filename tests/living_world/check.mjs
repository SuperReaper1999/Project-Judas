import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
const code = readFileSync(new URL('memory.js',import.meta.url));
const {createMemory,restoreMemory,advanceMemory,trustFor,deliver} =
    await import('data:text/javascript;base64,'+code.toString('base64'));
const book = createMemory('301',2,10);
const restore = data => restoreMemory(data,'301',2,10);
const give = (seq,id,amount) => deliver(book,seq,id,'help',amount);
give(1,'1',1);
advanceMemory(book,5);
assert.equal(trustFor(book,'1'),.5);
give(2,'1',-.75);
assert.equal(trustFor(book,'1'),-.25);
give(3,'2',1);
give(4,'3',1);
assert.deepEqual(book.records.map(r=>r.target),['2','3']);
const copy = restore(JSON.parse(JSON.stringify(book)));
assert.equal(deliver(copy,1,'1','help',1),false);
assert.deepEqual(copy,book);
give(5,'2',1);
assert.equal(trustFor(book,'2'),1);
assert.equal(copy.records[0].target,'2');
for(const patch of [{version:2},{tick:4},{tick:15},{owner:'302'},{sequence:7},
    {capacity:3},{extra:true},{records:[...book.records,book.records[0]]}])
    assert.throws(()=>restore({...book,...patch}));
for(const patch of [{target:'2'},{tick:99},{kind:''},{trust:NaN},{trust:2},{sequence:5}])
    assert.throws(()=>restore({...book,records:[{...book.records[0],...patch},book.records[1]]}));
assert.throws(()=>advanceMemory(book,2));
assert.throws(()=>give(6,'4',Infinity));
assert.throws(()=>give(6,42,1));
assert.throws(()=>createMemory('1',65,10));
advanceMemory(book,15);
assert.equal(book.records.length,0);
assert.equal(deliver(restore(book),5,'2','help',1),false);
console.log('Memory validation, isolation, expiry, saturated updates, ordering and replay passed');

const moduleText = readFileSync(new URL('witness/evidence.js',import.meta.url),'utf8')
    .replace('./memory.js','data:text/javascript;base64,'+code.toString('base64'));
const {witnessEvent,hearReport,reportFor,restoreWitnessMemory} =
    await import('data:text/javascript;base64,'+Buffer.from(moduleText).toString('base64'));
assert.deepEqual(restoreWitnessMemory(book,'301',2,10),book);
const first = createMemory('A',2,10);
const second = createMemory('B',2,10);
const third = createMemory('C',2,10);
const event = {tick:0,sequence:1,kind:'food',target:'101'};
const hit = {entityId:'101',visible:true,distance:3};
const sample = {cached:false,stale:false,age:0,targets:[hit]};
for (const patch of [{cached:true},{stale:true},{age:.01},{targets:[]},
    {targets:[{...hit,visible:null}]},{targets:[{...hit,visible:false}]},
    {targets:[{...hit,distance:7}]},{targets:[{...hit,entityId:'102'}]}])
    assert.equal(witnessEvent(first,event,{...sample,...patch},6,.8),false);
assert.equal(first.sequence,0);
assert.ok(witnessEvent(first,event,sample,6,.8));
const report = reportFor(first,'101');
advanceMemory(second,2);
for(const patch of [{confidence:1.1},{tick:3},{extra:1},{witness:'B'},{confidence:NaN}])
    assert.equal(hearReport(second,'A',{...report,...patch},.5,.8),false);
assert.ok(hearReport(second,'A',report,.5,.8));
assert.equal(trustFor(second,'101'),.4*(1-2/10));
advanceMemory(third,2);
assert.ok(hearReport(third,'B',reportFor(second,'101'),.5,.8));
assert.equal(reportFor(third,'101').confidence,.25);
assert.equal(hearReport(first,'C',reportFor(third,'101'),1,1),false);
assert.equal(hearReport(second,'C',reportFor(third,'101'),1,1),false);
assert.equal(trustFor(first,'101'),.8);
assert.equal(second.records[0].confidence,.5);
const saved = restoreWitnessMemory(JSON.parse(JSON.stringify(second)),'B',2,10);
assert.throws(()=>restoreWitnessMemory({...saved,records:[{...saved.records[0],confidence:5}]},'B',2,10));
for(const tick of [3,4]) {
    advanceMemory(saved,tick);
    deliver(saved,tick,String(tick),'hello',.1);
}
assert.equal(reportFor(saved,'101'),null);
assert.equal(hearReport(restoreWitnessMemory(saved,'B',2,10),'A',report,.5,.8),false);
advanceMemory(third,10);
assert.equal(third.records.length,0);
const late = createMemory('D',2,10);
advanceMemory(late,10);
assert.equal(hearReport(late,'A',report,1,1),false);
console.log('Visibility, forwarded confidence, replay, expiry, eviction and restore passed');
