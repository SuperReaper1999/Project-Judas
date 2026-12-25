import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
const {createPlan,restorePlan,advancePlan,abandon,completeStep,candidates}=await import(
    'data:text/javascript;base64,'+readFileSync(new URL('goals.js',import.meta.url)).toString('base64'));
const d={id:'task',steps:2,recipient:'eli',priority:.75,due:10};
const make=()=>createPlan('mara',[d]);
const restore=p=>restorePlan(JSON.parse(JSON.stringify(p)),'mara',[d]);
for(const bad of [{id:''},{steps:0},{steps:65536},{priority:Infinity},{due:1.2},{recipient:'mara'}])
    assert.throws(()=>createPlan('mara',[{...d,...bad}]));
assert.throws(()=>createPlan('mara',[d,d]));
assert.throws(()=>createPlan('mara',Array.from({length:17},(_,i)=>({...d,id:'g'+i}))));
const p=make();
assert.throws(()=>candidates(p,()=>NaN));
assert.equal(candidates(p,g=>g.priority)[0].facts.score,.75);
assert(!completeStep(p,d.id,1));
assert(completeStep(p,d.id,0));
const q=restore(p);
assert(!completeStep(q,d.id,0));
assert(completeStep(q,d.id,1));
assert(!completeStep(restore(q),d.id,1));
assert(!abandon(q,d.id));
assert.deepEqual(candidates(q,()=>1),[]);
for(const bad of [{recipient:'other'},{progress:1},{ended:10},{status:'active'},{id:'other'}])
    assert.throws(()=>restore({...q,goals:[{...q.goals[0],...bad}]}));
assert.throws(()=>restore({...q,owner:'other'}));
assert.throws(()=>restore({...q,goals:[]}));
for(const t of [10,100]){
    const late=restore(p);
    advancePlan(late,t);
    assert.equal(restore(late).goals[0].ended,10);
    assert.equal(late.goals[0].status,'expired');
    assert(!completeStep(late,d.id,1));
    assert.throws(()=>advancePlan(late,1));
}
assert(abandon(p,d.id));
assert(!abandon(restore(p),d.id));
assert(!completeStep(p,d.id,1));
console.log('Commitment controls passed');
