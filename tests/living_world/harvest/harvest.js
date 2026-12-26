// One public pantry and one productive plot per resident. Integer fixed-step accounting.
export const capacity=3, cost=90;
const valid=ok=>{if (!ok) throw Error('Invalid harvest ledger');};
export function village(ids) {
    valid(Array.isArray(ids) && ids.length>0 && ids.length<=16 && new Set(ids).size===ids.length &&
          ids.every(id=>typeof id==='string' && /^[a-zA-Z0-9_.:-]{1,64}$/.test(id)));
    return {tick:0,stock:1,people:ids.map(id=>({id,hunger:0,work:0,meals:0}))};
}
export function restore(data,ids,exported=0,imported=0) {
    // The owner derives both transfer counts from validated receipts.
    valid([exported,imported].every(n=>Number.isSafeInteger(n) && n>=0));
    const v=village(ids);
    valid(data && Number.isSafeInteger(data.tick) && data.tick>=0 && data.tick<=1e12 &&
        Array.isArray(data.people) && data.people.length===ids.length);
    v.tick=data.tick;
    v.stock+=imported-exported;
    for (let i=0;i<ids.length;i++) {
        const r=data.people[i];
        valid(r && r.id===ids[i] && [r.work,r.meals,r.hunger].every(Number.isSafeInteger) &&
              r.work>=0 && r.meals>=0 && r.work+r.meals<=v.tick && r.hunger>=0 && r.hunger<=1000);
        v.people[i]={id:r.id,hunger:r.hunger,work:r.work,meals:r.meals};
        v.stock+=Math.floor(r.work/cost)-r.meals;
    }
    valid(v.stock===data.stock && v.stock>=0 && v.stock<=capacity);
    return v;
}
// Allocate available meals by need, with stable identity breaking ties.
export function entitled(v,r) {
    return r.hunger>=800 && v.people.filter(other=>other.hunger>r.hunger ||
        (other.hunger===r.hunger && other.id<r.id)).length<v.stock;
}
// Resolve against one pre-tick stock view, independent of agent callback order.
// Requests are arrival confirmations from the game, in roster order.
export function settle(v,tick,requests,closed) {
    valid(tick===v.tick+1 && Array.isArray(requests) && requests.length===v.people.length &&
        requests.every(a=>a==='grow'||a==='eat'||a==='wait') && typeof closed==='boolean');
    const meals=v.people.map((r,i)=>requests[i]==='eat' && entitled(v,r));
    const room=capacity-v.stock;
    let harvested=0;
    for (let i=0;i<v.people.length;i++) {
        const r=v.people[i];
        if (meals[i]) {
            v.stock--;
            r.meals++;
            r.hunger-=800;
        } else if (!closed && requests[i]==='grow' && harvested<room) {
            r.work++;
            if (r.work%cost===0) {
                harvested++;
                v.stock++;
            }
        }
        r.hunger=Math.min(1000,r.hunger+2);
    }
    v.tick=tick;
}
