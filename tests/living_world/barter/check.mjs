import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
const {market,balances,reason,change,settle,restore}=await import('data:text/javascript;base64,'+
    readFileSync(new URL('barter.js',import.meta.url)).toString('base64'));
const terms=['lot','Vale','Ridge',6],yes=[true,true],one=[true,false];
const p=market(...terms);
assert.throws(()=>market('lot','a','a',2));
assert.throws(()=>settle(p,'wrong',1,yes,yes));
assert(!settle(p,'lot',1,one,yes) && p.accepted===null);
assert(!settle(p,'lot',2,yes,yes) && p.accepted===2);
assert(!settle(p,'lot',3,yes,one));
assert.throws(()=>settle(p,'lot',3,yes,yes));
for (const event of ['spent','relief']) {
    const altered=restore(p,...terms);
    assert(change(altered,event) && !change(altered,event));
    assert(!settle(altered,'lot',4,yes,yes));
    assert(reason(altered) && altered.receipt===null);
}
const expired=restore(p,...terms);
for (let t=4;t<=6;t++) assert(!settle(expired,'lot',t,yes,t===6?yes:one));
assert.equal(reason(expired),'Expired');
assert(settle(p,'lot',4,yes,yes));
const saved=restore(JSON.parse(JSON.stringify(p)),...terms);
assert(!settle(saved,'lot',5,yes,yes) && !change(saved,'spent'));
assert.deepEqual(balances(saved),[{grain:1,timber:1},{grain:1,timber:1}]);
for (const bad of [{left:'other'},{spent:true},{relief:true},{receipt:2},{accepted:null},
                   {tick:3},{receipt:6},{amount:5},{id:'previous'}])
    assert.throws(()=>restore({...p,...bad},...terms));
console.log('Bilateral consent, expiry, eligibility, replay and invalid receipts passed');
