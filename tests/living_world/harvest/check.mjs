import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
const {village,restore,settle,cost,capacity}=await import('data:text/javascript;base64,'+
    readFileSync(new URL('harvest.js',import.meta.url)).toString('base64'));
for (const ids of [['a','b'],['b','a']]) {
    const v=village(ids);
    for (const r of v.people) r.hunger=1000;
    settle(v,1,['eat','eat'],false);
    assert.equal(v.people.find(r=>r.id==='a').meals,1);
    assert.equal(v.stock,0);
    const saved=structuredClone(v);
    assert.throws(()=>settle(v,1,['eat','grow'],false));
    assert.deepEqual(v,saved);
    settle(v,2,['eat','eat'],false);
    assert.equal(v.stock,0);
    for (let t=3;t<=cost+2;t++) settle(v,t,['grow','grow'],true);
    assert(v.people.every(r=>r.work===0));
    for (let t=0;t<cost*3;t++) settle(v,v.tick+1,['grow','grow'],false);
    assert.equal(v.stock,capacity);
    assert.equal(v.people.reduce((n,r)=>n+Math.floor(r.work/cost),0),capacity);
    assert.deepEqual(restore(v,ids),v);
    for (const bad of [{stock:1},{tick:2},{people:v.people.slice().reverse()},
        {people:[v.people[0],{...v.people[1],hunger:-1}]}])
        assert.throws(()=>restore({...v,...bad},ids));
}
const ids=['a','b'],v=village(ids);
v.people[0].hunger=810;
v.people[1].hunger=900;
settle(v,1,['eat','eat'],false);
assert.equal(v.people[1].meals,1);
assert.throws(()=>village(['a','a']));
for (let i=0;i<20000;i++) {
    settle(v,v.tick+1,v.people.map((r,j)=>r.hunger>=800 && v.stock && (i+j)%3?'eat':'grow'),i%31<5);
    assert.deepEqual(restore(v,ids),v);
}
assert(v.people.every(r=>r.meals>10));
const received={...village(['buyer']),stock:2};
assert.deepEqual(restore(received,['buyer'],0,1),received);
assert.throws(()=>restore(received,['buyer']));
assert.throws(()=>restore(received,['buyer'],1,0));
for (const count of [-1,1.5,NaN]) assert.throws(()=>restore(received,['buyer'],0,count));
assert.throws(()=>restore({...received,stock:4},['buyer'],0,3));
console.log('Scarcity, ties, replay, capacity, invalid saves and 20,000 settlement ticks passed');
