// Integer need units. The game supplies its own clock, station IDs and priority policy.
export function routine(owner,hunger,fatigue) {
    return restoreRoutine({owner,hunger,fatigue,eating:false,sleeping:false,worked:0},owner,0);
}

export function restoreRoutine(data,owner,tick) {
    if (!data || typeof owner!=='string' || !owner.length || owner.length>64 ||
        data.owner!==owner || !Number.isSafeInteger(tick) || tick<0 ||
        !Number.isSafeInteger(data.worked) || data.worked<0 || data.worked>tick ||
        typeof data.eating!=='boolean' || typeof data.sleeping!=='boolean' ||
        ![data.hunger,data.fatigue].every(n=>Number.isInteger(n) && n>=0 && n<=1000) ||
        (data.eating && data.hunger===0) || (data.sleeping && data.fatigue===0))
        throw Error('Invalid village routine');
    return {owner,hunger:data.hunger,fatigue:data.fatigue,eating:data.eating,
            sleeping:data.sleeping,worked:data.worked};
}

export function onShift(tick) {
    return (tick-1)%1200<720;
}

// Keep a need active through travel and service, even over a shift boundary.
export function advance(r,tick) {
    r.hunger=Math.min(1000,r.hunger+1);
    r.fatigue=Math.min(1000,r.fatigue+1);
    if (r.hunger>=800) r.eating=true;
    if (r.fatigue>=950 || (!onShift(tick) && r.fatigue>=450)) r.sleeping=true;
}

export function option(action,target,score) {
    return {action,target,facts:{score}};
}

export function choices(r,tick,stations,open) {
    const list=[option('wait',r.owner,.05)];
    if (r.eating && open(stations.food)) list.push(option('eat',stations.food,1));
    if (r.sleeping && open(stations.bed)) list.push(option('sleep',stations.bed,.95));
    if (onShift(tick) && open(stations.job)) list.push(option('work',stations.job,.45));
    return list;
}

// Call exactly once on a fixed tick after verifying physical arrival and eligibility.
export function serve(r,action,tick) {
    if (action==='work' && onShift(tick)) r.worked++;
    if (action==='eat' && r.eating) {
        r.hunger=Math.max(0,r.hunger-21);
        r.eating=r.hunger>0;
    }
    if (action==='sleep' && r.sleeping) {
        r.fatigue=Math.max(0,r.fatigue-9);
        r.sleeping=r.fatigue>0;
    }
}
