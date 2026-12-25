import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
const {offer,restoreJob,pending,maintain,reply,contribute}=await import(
    'data:text/javascript;base64,'+readFileSync(new URL('cooperation.js',import.meta.url)).toString('base64'));
const make=()=>offer('task','a','b',5,12,3);
const load=(j,t)=>restoreJob(JSON.parse(JSON.stringify(j)),make(),t);
const step=(j,t)=>contribute(j,'task','a','b',t);
for (const args of [['','a','b',1,5,1],['x','a','a',1,5,1],['x','a','b',3,5,3],
                    ['x','a','b',1,5,0],['x','a','b',1,90000,65536]])
    assert.throws(()=>offer(...args));
const j=make();
assert(!step(j,5));
assert(!reply(j,'other','b',true,5));
assert(!reply(j,'task','a',true,5));
assert(!reply(j,'task','b',true,12));
assert(reply(j,'task','b',true,5));
assert(!reply(j,'task','b',false,5));
assert(!contribute(j,'task','a','stranger',6));
assert(!step(j,6));
assert(!step(j,6));
assert.equal(j.progress,1);
const copy=load(j,7);
assert(!step(copy,6));
assert(!step(copy,8));
assert(step(copy,10));
assert(!step(load(copy,11),11));
assert(!pending(copy));
for(const bad of [{to:'c'},{id:'task2'},{from:'b'},{progress:0},{ended:8},{status:'accepted'},
                  {cost:1},{last:11},{until:13},{version:2}])
    assert.throws(()=>load({...copy,...bad},10));
maintain(j,14,true);
assert.equal(load(j,14).ended,12);
assert(!step(j,15));
const closed=make();
maintain(closed,6,false);
assert(!reply(load(closed,8),'task','b',true,8));
const refusal=make();
assert(reply(refusal,'task','b',false,6));
maintain(refusal,15,true);
assert.equal(load(refusal,15).status,'declined');
console.log('Addressed offer, replay, interrupted progress, expiry, cancellation and invalid restores passed');
