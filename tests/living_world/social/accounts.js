// One bounded dispute per listener. Keep at most one account per direct source.
// Sequence is the game's ordered event ID, never the transient signal number.
function validId(id) {
    return typeof id==='string' && /^[A-Za-z0-9_.:-]{1,64}$/.test(id);
}

function validEvent(e) {
    return e && Number.isSafeInteger(e.sequence) && e.sequence>0 &&
        Number.isSafeInteger(e.tick) && e.tick>=0 && validId(e.target) && validId(e.kind);
}

export function emptyAccounts() {
    return {version:1, sequence:0, tick:0, kind:null, target:null, reports:[]};
}

export function accept(state, owner, sender, message, now, lifetime) {
    if (!validEvent(message) || !validId(owner) || !validId(sender) || owner===sender ||
        message.witness!==sender || message.confidence!==1 ||
        !Number.isSafeInteger(now) || !Number.isSafeInteger(lifetime) || lifetime<=0 ||
        message.tick>now || now-message.tick>=lifetime ||
        (message.claim!==1 && message.claim!==-1) ||
        message.sequence<state.sequence || message.tick<state.tick) return false;
    if (message.sequence>state.sequence) {
        state.sequence=message.sequence;
        state.tick=message.tick;
        state.kind=message.kind;
        state.target=message.target;
        state.reports=[];
    }
    if (state.tick!==message.tick || state.target!==message.target || state.kind!==message.kind ||
        state.reports.length>=4 || state.reports.some(r=>r.sender===sender)) return false;
    state.reports.push({sender,claim:message.claim});
    return true;
}

export function restoreAccounts(data,owner,now) {
    if (data?.version!==1 || !Array.isArray(data.reports) || data.reports.length>4 ||
        !Number.isSafeInteger(now) || now<0) throw Error('Invalid account snapshot');
    const result=emptyAccounts();
    if (!data.reports.length) {
        if (data.sequence!==0 || data.tick!==0 || data.kind!==null || data.target!==null)
            throw Error('Missing accounts');
        return result;
    }
    for (const r of data.reports) {
        if (!r || !accept(result,owner,r.sender,{sequence:data.sequence,tick:data.tick,
            kind:data.kind,target:data.target,witness:r.sender,confidence:1,claim:r.claim},
            data.tick,1) || data.tick>now) throw Error('Invalid saved account');
    }
    return result;
}

// Compare the strongest independent source on each side. No relationship writes.
export function opinion(state,now,lifetime,reliability) {
    const age=now-state.tick;
    if (!Number.isSafeInteger(now) || !Number.isSafeInteger(lifetime) || age<0 || age>=lifetime) return 0;
    let positive=0,negative=0;
    for (const report of state.reports) {
        const weight=reliability(report.sender);
        if (!Number.isFinite(weight) || weight<=0 || weight>1) continue;
        if (report.claim>0) positive=Math.max(positive,weight);
        else negative=Math.max(negative,weight);
    }
    return (positive-negative)*(1-age/lifetime);
}
