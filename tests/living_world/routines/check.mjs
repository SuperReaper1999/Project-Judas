import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
const {routine,restoreRoutine,advance,onShift,serve,choices}=await import(
    'data:text/javascript;base64,'+readFileSync(new URL('routine.js',import.meta.url)).toString('base64'));

const r=routine('a',799,948);
assert(onShift(720) && !onShift(721) && !onShift(1200) && onShift(1201));
advance(r,720);
assert(r.eating && !r.sleeping);
serve(r,'eat',720);
assert.equal(r.hunger,779);
assert(r.eating); // Don't drop the meal halfway through.
advance(r,721);
assert(r.sleeping);
const sites={job:'field',food:'stall',bed:'house'};
assert.deepEqual(choices(r,721,sites,()=>true).map(c=>c.action),['wait','eat','sleep']);
assert.deepEqual(choices(r,722,sites,()=>false).map(c=>c.action),['wait']);
serve(r,'work',721);
assert.equal(r.worked,0);
const restored=restoreRoutine(JSON.parse(JSON.stringify(r)),'a',721);
assert.deepEqual(restored,r);
for (let t=722;t<=1200;t++) {
    advance(restored,t);
    if (restored.eating) serve(restored,'eat',t);
    else serve(restored,'sleep',t);
}
assert(!restored.eating && !restored.sleeping);
serve(restored,'work',1201);
assert.equal(restored.worked,1);
for(const bad of [{owner:'b'},{worked:722},{fatigue:Infinity},{hunger:1001},{hunger:0},
                  {sleeping:0},{worked:-1},{hunger:.1}])
    assert.throws(()=>restoreRoutine({...r,...bad},'a',721));
console.log('Shift boundaries, unavailable stations, need persistence and restore validation passed');
