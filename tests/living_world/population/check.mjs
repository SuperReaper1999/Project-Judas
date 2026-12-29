import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';

// Supply the generated extended project as an optional second fixture.
async function check(path,size) {
    const {count,schedule,travel}=await import('data:text/javascript;base64,'+
        readFileSync(path).toString('base64'));
    assert.equal(count,size);
    const period=count===3?3:4, slots=count/period, end=(count-1)*72;
    let rows=Array.from({length:count},()=>({near:true,last:0}));
    let peakRemote=0,peakChanges=0;
    for (let t=1;t<=30000;t++) {
        const x=Math.abs((t%(4*end))-2*end)/2;
        // Include rapid comparison toggles and a full, uninterrupted tour.
        const full=t>4000 && t%701<38;
        let work=0,changes=0,remote=0;
        rows.forEach((r,i)=>{
            const q=schedule(i,t,x,r.near,full,r.last);
            const due=i%period===(t-1)%period;
            if (q.near!==r.near) {
                changes++;
                assert(due && Math.abs(x-72*i)>25);
            }
            assert(q.steps>=0 && q.steps<=period);
            if (!r.near && !due) assert.equal(q.steps,0);
            r.near=q.near;
            r.last+=q.steps;
            work+=q.steps;
            remote+=q.steps-Number(r.near);
            assert(t-r.last>=0 && t-r.last<period);
            if (r.near) assert.equal(r.last,t);
            else assert(Math.abs(x-72*i)>25);
        });
        assert(changes<=slots && remote<=count && work<=2*count-slots);
        peakRemote=Math.max(peakRemote,remote);
        peakChanges=Math.max(peakChanges,changes);
        if (t%137===0) rows=JSON.parse(JSON.stringify(rows));
    }
    assert.equal(peakRemote,count);
    assert.equal(peakChanges,slots);
    assert.throws(()=>schedule(0,12,0,false,false,1));
    assert.throws(()=>schedule(0,10,0,true,false,8));
    assert.throws(()=>schedule(0,10,0,false,false,10));
    // Plausible age but the wrong district phase, including on a non-slot tick.
    assert.throws(()=>schedule(0,period+1,0,false,false,2));
    assert.throws(()=>schedule(count,1,0,true,false,0));
    assert.throws(()=>schedule(0,1.5,0,true,false,0));
    const p={x:0,y:0};
    for (let i=0;i<100;i++) {
        const prev={...p};
        travel(p,{x:3,y:4});
        assert(Math.hypot(p.x-prev.x,p.y-prev.y)<=.100001);
    }
    assert(Math.hypot(p.x-3,p.y-4)<.12);
    console.log({count,ticks:30000,peakRemote,peakChanges});
}
await check(new URL('schedule.js',import.meta.url),3);
if (process.argv[2]) await check(process.argv[2]+'/Assets/schedule.js',8);
