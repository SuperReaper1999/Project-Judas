import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
const {count,schedule,travel}=await import('data:text/javascript;base64,'+
    readFileSync(new URL('schedule.js',import.meta.url)).toString('base64'));
const rows=Array.from({length:count},()=>({near:true,last:0}));
for (let t=1;t<=30000;t++) {
    const x=Math.abs((t%576)-288)/2;
    let work=0,changes=0;
    rows.forEach((r,i)=>{
        const q=schedule(i,t,x,r.near,false,r.last);
        if (q.near!==r.near) {
            changes++;
            assert(Math.abs(x-72*i)>25);
        }
        r.near=q.near;
        r.last+=q.steps;
        work+=q.steps;
        assert(t-r.last>=0 && t-r.last<count);
        if (r.near) assert.equal(r.last,t);
    });
    assert(changes<=1 && work<=count*2-1);
}
assert.throws(()=>schedule(0,12,0,false,false,1));
assert.throws(()=>schedule(0,10,0,true,false,8));
assert.throws(()=>schedule(0,10,0,false,false,10));
const p={x:0,y:0};
for (let i=0;i<100;i++) {
    const prev={...p};
    travel(p,{x:3,y:4});
    assert(Math.hypot(p.x-prev.x,p.y-prev.y)<=.100001);
}
assert(Math.hypot(p.x-3,p.y-4)<.12);
console.log('30,000 survey steps, bounded handoffs, invalid clocks and travel passed');
