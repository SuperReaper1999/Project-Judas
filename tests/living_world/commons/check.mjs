import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
const {open,advance,vote,collect,restore}=await import('data:text/javascript;base64,'+
    readFileSync(new URL('commons.js',import.meta.url)).toString('base64'));
const terms={group:'A',request:'winter',members:['a','b','c'],recipient:'d',
             stock:5,amount:3,start:3,close:8,expires:11};
for (const bad of [{members:[]},{members:['a','a']},{members:['d']},{members:Array(17).fill('x')},
                   {amount:6},{amount:0},{close:11},{stock:Infinity},{request:''}])
    assert.throws(()=>open({...terms,...bad}));
const p=open(terms);
const ballot=m=>vote(p,'winter',m,true);
assert(!ballot('d') && !vote(p,'old','a',true) && ballot('a') && !ballot('a'));
assert(!collect(p,'winter','d'));
const missed=restore(p,terms,3);
advance(missed,8);
assert.equal(missed.status,'retained');
assert(ballot('b'));
advance(p,8);
assert(!ballot('c') && !collect(p,'winter','a') && !collect(p,'old','d'));
const late=restore(p,terms,8);
advance(late,11);
assert(!collect(late,'winter','d') && late.stock===5 && late.status==='expired');
assert(collect(p,'winter','d'));
advance(p,12);
const saved=restore(JSON.parse(JSON.stringify(p)),terms,12);
assert.deepEqual(saved,p);
assert(!collect(saved,'winter','d') && saved.stock===2 && saved.received===3);
for (const bad of [{votes:[p.votes[0],p.votes[0]]},{received:0},{stock:5},{deliveredAt:11},
                   {members:['b','a','c']},{votes:[]},{status:'retained'},{extra:true}])
    assert.throws(()=>restore({...p,...bad},terms,12));
assert.throws(()=>advance(p,11));
console.log('Community allocation, quorum, expiry, conservation and restore passed');
