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
