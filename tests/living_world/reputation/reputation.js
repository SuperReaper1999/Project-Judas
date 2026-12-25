import {deliver} from './memory.js';

// A game maps positive visible evidence to an outcome. Never infer the
// opposite outcome from an absent, unknown or occluded observation.
export function visibleOutcome(sample, markers, radius) {
    if (!Number.isFinite(radius) || radius<=0 || sample?.cached!==false ||
        sample.stale!==false || sample.age!==0 || !Array.isArray(sample.targets)) return 0;
    let result=0;
    for (const hit of sample.targets) {
        if (hit.visible!==true || !Number.isFinite(hit.distance) ||
            hit.distance<0 || hit.distance>radius) continue;
        const value=markers.get(hit.entityId);
        if (value!==1 && value!==-1) continue;
        if (result && result!==value) return 0;
        result=value;
    }
    return result;
}

// The listener has its own ordered P1 relationship stream. The receipt
// ties all changes to one P3 dispute, independent of delivery retries.
export function settle(state, event, result, lifetime, weight) {
    const {accounts,book,receipt}=state;
    if ((result!==1 && result!==-1) || !Number.isFinite(weight) || weight<=0 || weight>1 ||
        !Number.isSafeInteger(lifetime) || lifetime<=0 ||
        accounts.sequence!==event.sequence || accounts.tick!==event.tick ||
        accounts.target!==event.target || accounts.kind!==event.kind ||
        !accounts.reports.length || accounts.reports.length>book.capacity ||
        book.tick<accounts.tick || book.tick-accounts.tick>=lifetime ||
        (receipt && receipt.sequence>=accounts.sequence)) return false;
    const next={...book};
    const seen=[];
    for (const {sender,claim} of accounts.reports) {
        if (sender===book.owner || seen.includes(sender) || (claim!==1 && claim!==-1)) return false;
        seen.push(sender);
        const accurate=claim===result;
        deliver(next,next.sequence+1,sender,accurate?'confirmed':'contradicted',accurate?weight:-weight);
    }
    state.book=next;
    state.receipt={sequence:accounts.sequence,tick:book.tick,result};
    return true;
}

export function checkReceipt(state) {
    const {receipt:r,accounts:a,book:b}=state;
    if (r===null) return;
    if (!r || !Number.isSafeInteger(r.sequence) || r.sequence<1 || r.sequence>a.sequence ||
        !Number.isSafeInteger(r.tick) || r.tick<0 || r.tick>b.tick ||
        (r.sequence===a.sequence && r.tick<a.tick) || (r.result!==1 && r.result!==-1))
        throw Error('Invalid verification receipt');
}
