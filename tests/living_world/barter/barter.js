// A single bilateral lot. Both stores remain authoritative until the market exchange.
const valid=ok=>{if (!ok) throw Error('Invalid market ledger');};
export function market(id,left,right,deadline) {
    valid([id,left,right].every(k=>typeof k==='string' && /^[a-zA-Z0-9_.:-]{1,64}$/.test(k)) &&
        left!==right && Number.isSafeInteger(deadline) && deadline>0);
    return {id,left,right,deadline,tick:0,spent:false,relief:false,accepted:null,receipt:null};
}
// Vale starts with two grain, Ridge with two timber. Protect one unit each.
// Only the two explicit outside transactions and this lot can change these balances.
export function balances(p) {
    const n=p.receipt===null?0:1;
    return [{grain:2-Number(p.spent)-n,timber:n},{grain:Number(p.relief)+n,timber:2-n}];
}
export function reason(p) {
    if (p.receipt!==null) return 'Exchanged';
    if (p.tick>=p.deadline) return 'Expired';
    const [a,b]=balances(p);
    if (a.grain<=1 || b.timber<=1) return 'Reserve protected';
    if (b.grain || a.timber) return 'Demand met';
    return '';
}
export function change(p,event) {
    if (p.receipt!==null || p.tick>=p.deadline || (event!=='spent' && event!=='relief') || p[event])
        return false;
    p[event]=true;
    return true;
}
// One host call after both decisions. Never promote a fresh agreement to delivery in the same tick.
export function settle(p,id,tick,agree,arrived) {
    valid(id===p.id && tick===p.tick+1 && Number.isSafeInteger(tick) &&
        [agree,arrived].every(pair=>Array.isArray(pair) && pair.length===2 &&
            typeof pair[0]==='boolean' && typeof pair[1]==='boolean'));
    p.tick=tick;
    if (reason(p) || !agree[0] || !agree[1]) return false;
    if (p.accepted===null) p.accepted=tick;
    else if (arrived[0] && arrived[1]) {
        p.receipt=tick;
        return true;
    }
    return false;
}
export function restore(data,id,left,right,deadline) {
    const p=market(id,left,right,deadline);
    valid(data && Object.keys(data).length===Object.keys(p).length &&
        data.id===id && data.left===left && data.right===right && data.deadline===deadline &&
        Number.isSafeInteger(data.tick) && data.tick>=0 &&
        typeof data.spent==='boolean' && typeof data.relief==='boolean');
    p.tick=data.tick;
    p.spent=data.spent;
    p.relief=data.relief;
    for (const key of ['accepted','receipt']) {
        const t=data[key];
        valid(t===null || (Number.isSafeInteger(t) && t>0 && t<=p.tick && t<deadline));
        p[key]=t;
    }
    valid(p.receipt===null || (p.accepted!==null && p.receipt>p.accepted && !p.spent && !p.relief));
    return p;
}
