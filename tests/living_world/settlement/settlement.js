import {village,restore as pantry,settle as farm,entitled} from './harvest.js';
import {market,restore as contract,settle as exchange} from './barter.js';
import {createPlan,restorePlan,advancePlan,completeStep} from './goals.js';
import {createMemory,advanceMemory,restoreMemory,deliver,trustFor} from './memory.js';

const ids=['301'],due=450,last=1500;
const promise=[{id:'first',recipient:'Ridge',priority:.95,steps:1,due}];
const valid=ok=>{if (!ok) throw Error('Inconsistent settlement checkpoint');};
export function create() {
    const vale=village(ids);
    vale.people[0].hunger=800;
    const book=createMemory('Ridge',1,36000);
    deliver(book,1,'Vale','helped',.4);
    return {vale,book,plan:createPlan('Vale',promise),closed:false,frost:false,
        lots:[market('first','Vale','Ridge',due),market('second','Vale','Ridge',last)],meals:[]};
}
export function goods(s) {
    const sent=s.lots.filter(p=>p.receipt!==null).length;
    return {grain:sent-s.meals.length,timber:3-sent,sent};
}
export function trust(s) {return trustFor(s.book,'Vale');}
export function current(s) {return s.lots[s.plan.goals[0].status==='active'?0:1];}
export function hungry(s) {
    return !s.meals.length || s.vale.tick-s.meals[s.meals.length-1]>=400;
}
export function available(s) {
    const p=current(s),g=goods(s);
    return !s.closed && p.receipt===null && p.tick+1<p.deadline && s.vale.stock>1 &&
        g.grain===0 && g.timber>1 && hungry(s);
}
export function advance(s,actions,consent,arrival) {
    const v=s.vale,t=v.tick+1,active=current(s);
    const eligible=available(s) && trust(s)>.15 && !entitled(v,v.people[0]);
    farm(v,t,[actions[0]],s.frost);
    if (actions[1]==='eat' && goods(s).grain && hungry(s)) s.meals.push(t);
    advancePlan(s.plan,t);
    advanceMemory(s.book,t);
    const goal=s.plan.goals[0];
    if (goal.status==='expired' && goal.ended===t) deliver(s.book,2,'Vale','missed',-.7);
    for (const p of s.lots) {
        const ok=p===active && eligible && v.stock>1 && actions[0]==='wait' && actions[1]==='wait';
        if (exchange(p,p.id,t,ok?consent:[false,false],arrival)) {
            v.stock--;
            if (p===s.lots[0]) valid(completeStep(s.plan,'first',0));
            deliver(s.book,p===s.lots[0]?2:3,'Vale','traded',.2);
        }
    }
}
export function restore(data,exported=0,imported=0) {
    valid(Number.isSafeInteger(exported) && exported>=0);
    const s=create();
    valid(data && typeof data.closed==='boolean' && typeof data.frost==='boolean' &&
        Array.isArray(data.lots) && data.lots.length===2 && Array.isArray(data.meals) && data.meals.length<=2);
    s.closed=data.closed;
    s.frost=data.frost;
    s.lots=s.lots.map((p,i)=>contract(data.lots[i],p.id,p.left,p.right,p.deadline));
    const [a,b]=s.lots,t=a.tick;
    valid(b.tick===t && s.lots.every(p=>!p.spent && !p.relief));
    s.vale=pantry(data.vale,ids,goods(s).sent+exported,imported);
    s.plan=restorePlan(data.plan,'Vale',promise);
    const g=s.plan.goals[0];
    valid(s.vale.tick===t && s.plan.tick===t && g.status!=='impossible' &&
        (a.receipt!==null ? g.status==='fulfilled' && g.ended===a.receipt : g.status!=='fulfilled'));
    for (let i=0;i<data.meals.length;i++) {
        const m=data.meals[i],r=s.lots[i].receipt;
        valid(Number.isSafeInteger(m) && m<=t && r!==null && m>r);
        s.meals.push(m);
    }
    if (b.accepted!==null) valid(s.meals.length>0 && b.accepted>s.meals[0]+400);
    const actual=restoreMemory(data.book,'Ridge',1,36000);
    // Reconstruct the expected public history without applying gameplay rewards.
    if (g.ended!==null) {
        advanceMemory(s.book,g.ended);
        deliver(s.book,2,'Vale',a.receipt?'traded':'missed',a.receipt ? .2 : -.7);
    }
    if (b.receipt!==null) {
        advanceMemory(s.book,b.receipt);
        deliver(s.book,3,'Vale','traded',.2);
    }
    advanceMemory(s.book,t);
    valid(actual.tick===t && actual.sequence===s.book.sequence && actual.records.length===s.book.records.length &&
        actual.records.every((r,i)=>r.target==='Vale' && r.tick===s.book.records[i].tick &&
            r.kind===s.book.records[i].kind && Math.abs(r.trust-s.book.records[i].trust)<1e-6));
    return s;
}
