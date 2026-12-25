import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
const path=name=>readFileSync(new URL(name,import.meta.url),'utf8');
const url=text=>'data:text/javascript;base64,'+Buffer.from(text).toString('base64');
const memory=url(path('../memory.js'));
const {createMemory,advanceMemory,deliver}=await import(memory);
const {settle,checkReceipt,visibleOutcome}=await import(url(path('reputation.js').replace('./memory.js',memory)));
const book=createMemory('B',2,100);
deliver(book,1,'A','prior',.9);
deliver(book,2,'C','prior',.3);
advanceMemory(book,15);
const event={sequence:3,tick:10,target:'101',kind:'market'};
const reports=[{sender:'A',claim:1},{sender:'C',claim:-1}];
const initial={book,receipt:null,accounts:{...event,reports}};
const markers=new Map([['101',1],['601',-1]]);
const hit={entityId:'601',distance:1,visible:true};
const clear={age:0,stale:false,cached:false,targets:[hit]};
assert.equal(visibleOutcome(clear,markers,1),-1);
for(const patch of [{age:1},{cached:true},{stale:true},{targets:[]},
    {targets:[{...hit,visible:null}]},{targets:[{...hit,visible:false}]},
    {targets:[{...hit,distance:1.01}]},{targets:[hit,{...hit,entityId:'101'}]}])
    assert.equal(visibleOutcome({...clear,...patch},markers,1),0);
const apply=(s,result=-1,e=event,ttl=10)=>settle(s,e,result,ttl,.8);
for (const patch of [{sequence:4},{tick:9},{kind:'other'},{target:'102'}])
    assert.equal(apply(initial,-1,{...event,...patch}),false);
assert.equal(apply(initial,0),false);
assert.equal(apply(initial,1,event,5),false);
for (const sender of ['A','B']) {
    const bad=structuredClone(initial);
    bad.accounts.reports[1].sender=sender;
    assert.equal(apply(bad),false);
    assert.deepEqual(bad.book,initial.book);
}
for (const result of [-1,1]) {
    const s=structuredClone(initial);
    assert.ok(apply(s,result));
    const saved=JSON.parse(JSON.stringify(s));
    checkReceipt(saved);
    assert.equal(apply(saved,-result),false);
    assert.deepEqual(s,saved);
    assert.equal(s.book.records[result===1?0:1].trust,1);
    assert.equal(s.book.records[result===1?1:0].kind,'contradicted');
    for (const patch of [{sequence:4},{tick:16},{result:0}])
        assert.throws(()=>checkReceipt({...s,receipt:{...s.receipt,...patch}}));
}
console.log('Fresh sight, event binding, expiry, atomic updates and receipt replay passed');
