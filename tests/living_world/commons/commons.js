// One identified allocation. Freeze membership for the ballot. The host owns the clock.
function valid(ok) {
    if (!ok) throw Error('Invalid community allocation');
}
export function open(terms) {
    const {group,request,members,recipient,stock,amount,start,close,expires}=terms;
    valid(Array.isArray(members) && members.length>=1 && members.length<=16 &&
        new Set(members).size===members.length && !members.includes(recipient) &&
        [group,request,recipient,...members].every(k=>typeof k==='string' && /^[a-zA-Z0-9_.:-]{1,64}$/.test(k)) &&
        [stock,amount,start,close,expires].every(Number.isSafeInteger) &&
        amount>0 && amount<=stock && start>=0 && start<close && close<expires);
    return {group,request,members:members.slice(),recipient,stock,amount,start,close,expires,
            tick:start,votes:[],status:'voting',received:0,deliveredAt:null};
}
export function advance(p,tick) {
    valid(Number.isSafeInteger(tick) && tick>=p.tick);
    p.tick=tick;
    if (p.status==='voting' && tick>=p.close)
        p.status=p.votes.filter(v=>v.share).length*2>p.members.length?'approved':'retained';
    if (p.status==='approved' && tick>=p.expires) p.status='expired';
}
export function vote(p,request,member,share) {
    if (p.status!=='voting' || request!==p.request || !p.members.includes(member) ||
        typeof share!=='boolean' || p.votes.some(v=>v.member===member)) return false;
    p.votes.push({member,share,tick:p.tick});
    return true;
}
// Caller verifies arrival. Debit and credit in the same fixed update.
export function collect(p,request,recipient) {
    if (request!==p.request || recipient!==p.recipient || p.status!=='approved') return false;
    p.stock-=p.amount;
    p.received=p.amount;
    p.deliveredAt=p.tick;
    p.status='delivered';
    return true;
}
export function restore(data,terms,tick) {
    const p=open(terms);
    valid(data && Array.isArray(data.votes) && data.votes.length<=p.members.length &&
          Object.keys(data).length===Object.keys(p).length);
    for (const v of data.votes) {
        valid(v && Object.keys(v).length===3);
        advance(p,v.tick);
        valid(vote(p,terms.request,v.member,v.share));
    }
    if (data.deliveredAt!==null) {
        advance(p,data.deliveredAt);
        valid(collect(p,p.request,p.recipient));
    }
    advance(p,tick);
    valid(Array.isArray(data.members) && data.members.length===p.members.length &&
        p.members.every((m,i)=>data.members[i]===m));
    for (const key of Object.keys(p))
        if (key!=='members' && key!=='votes') valid(data[key]===p[key]);
    return p;
}
