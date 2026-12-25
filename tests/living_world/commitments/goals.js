// Fixed roster per saved plan. Retain terminal rows as replay guards.
function valid(ok) {
    if (!ok) throw Error('Invalid goal plan or checkpoint');
}
function key(id) {
    return typeof id==='string' && /^[A-Za-z0-9_.:-]{1,64}$/.test(id);
}
function count(n) {
    return Number.isSafeInteger(n) && n>=0;
}
export function createPlan(owner, definitions) {
    valid(key(owner) && Array.isArray(definitions) && definitions.length<=16);
    const goals=[];
    for (const d of definitions) {
        valid(d && key(d.id) && !goals.some(g=>g.id===d.id) &&
            (d.recipient===null || (key(d.recipient) && d.recipient!==owner)) &&
            Number.isFinite(d.priority) && d.priority>=0 && d.priority<=1 &&
            count(d.steps) && d.steps>0 && d.steps<=65535 &&
            count(d.due) && d.due>0);
        goals.push({id:d.id,recipient:d.recipient,priority:d.priority,steps:d.steps,due:d.due,
                    progress:0,status:'active',ended:null});
    }
    return {version:1,owner,tick:0,goals};
}

export function restorePlan(data,owner,definitions) {
    const plan=createPlan(owner,definitions);
    valid(data?.version===1 && data.owner===owner && count(data.tick) &&
          Array.isArray(data.goals) && data.goals.length===plan.goals.length);
    for (const g of plan.goals) {
        const row=data.goals.find(r=>r?.id===g.id);
        valid(row && row.recipient===g.recipient && row.due===g.due &&
            row.priority===g.priority && row.steps===g.steps && count(row.progress) &&
            row.progress<=g.steps && (row.status==='fulfilled')===(row.progress===g.steps));
        if (row.status==='active') valid(row.ended===null && data.tick<g.due);
        else {
            valid(count(row.ended) && row.ended<=data.tick);
            if (row.status==='expired') valid(row.ended===g.due);
            else valid(['fulfilled','impossible'].includes(row.status) && row.ended<g.due);
        }
        g.progress=row.progress;
        g.status=row.status;
        g.ended=row.ended;
    }
    plan.tick=data.tick;
    return plan;
}

// Call before choosing actions. A deadline is exclusive even after a tick jump.
export function advancePlan(plan,tick) {
    valid(count(tick) && tick>=plan.tick);
    plan.tick=tick;
    for (const g of plan.goals) {
        if (g.status==='active' && tick>=g.due) {
            g.status='expired';
            g.ended=g.due;
        }
    }
}

export function abandon(plan,id) {
    const g=plan.goals.find(item=>item.id===id);
    if (g?.status!=='active') return false;
    g.status='impossible';
    g.ended=plan.tick;
    return true;
}

// The caller checks the actual game event and supplies its expected milestone.
// True only for the first accepted occurrence of that step.
export function completeStep(plan,id,expected) {
    const g=plan.goals.find(item=>item.id===id);
    if (g?.status!=='active' || g.progress!==expected) return false;
    g.progress++;
    if (g.progress===g.steps) {
        g.status='fulfilled';
        g.ended=plan.tick;
    }
    return true;
}

// UtilityAgent owns ranking, tie breaks, cancellation and action lifetime.
export function candidates(plan,priority) {
    return plan.goals.filter(g=>g.status==='active').map(g=>{
        const score=priority(g);
        valid(Number.isFinite(score) && score>=0 && score<=1);
        return {action:'pursue',target:g.id,facts:{score}};
    });
}
