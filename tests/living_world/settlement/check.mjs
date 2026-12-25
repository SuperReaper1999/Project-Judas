import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
const read=name=>readFileSync(new URL(name,import.meta.url),'utf8');
const url=code=>'data:text/javascript;base64,'+Buffer.from(code).toString('base64');
let code=read('settlement.js');
for (const [module,path] of Object.entries({harvest:'harvest/',barter:'barter/',goals:'commitments/',memory:''}))
    code=code.replace('./'+module+'.js',url(read('../'+path+module+'.js')));
const {create,advance,restore,goods,trust}=await import(url(code));
const yes=[true,true];
const tick=(s,a='wait',b='wait')=>advance(s,[a,b],yes,yes);
const s=create();
tick(s,'eat');
for (let i=0;i<90;i++) tick(s,'grow');
tick(s);
assert.equal(s.lots[0].accepted,null);
for (let i=0;i<90;i++) tick(s,'grow');
tick(s);
assert(s.lots[0].accepted && !s.lots[0].receipt);
const interrupted=restore(s);
interrupted.closed=true;
while (interrupted.vale.tick<450) tick(interrupted);
interrupted.closed=false;
for (let i=0;i<30;i++) tick(interrupted);
assert.equal(interrupted.plan.goals[0].status,'expired');
assert(trust(interrupted)<0 && !goods(interrupted).sent);
assert.deepEqual(restore(interrupted),interrupted);
tick(s);
assert.equal(s.vale.stock,1);
assert.equal(goods(s).sent,1);
tick(s,'wait','eat');
assert.equal(s.meals.length,1);
for (const corrupt of [d=>d.vale.stock++,d=>d.meals.push(200),d=>d.book.records[0].trust=1,
    d=>d.plan.goals[0].ended++,d=>d.lots[1].accepted=100,d=>d.lots[0].receipt=null]) {
    const bad=structuredClone(s);
    corrupt(bad);
    assert.throws(()=>restore(bad));
}
for (let i=0;i<1200;i++) {
    advance(s,[s.vale.people[0].hunger>=800?'eat':s.vale.stock<2?'grow':'wait','wait'],yes,yes);
    assert.deepEqual(restore(s),s);
}
assert.equal(goods(s).sent,2);
assert.equal(goods(s).timber,1);
assert(trust(s)>.7);
console.log('Integrated ledger, broken promise, two deliveries and cross-record corruption passed');
