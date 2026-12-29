// The generator selects three towns (one per tick) or eight (two per tick).
export const count=3, spacing=72, speed=.5;
const period=count===3?3:4;
export function schedule(i,t,x,detailed,full,last) {
    if (!Number.isSafeInteger(t) || t<1 || !Number.isInteger(i) || i<0 || i>=count)
        throw Error('Invalid population slot');
    const phase=i%period;
    // A parked town's clock must coincide with its last slot, even on restore.
    const previous=t-1;
    const lag=(previous%period+period-1-phase)%period;
    const expected=detailed ? previous : Math.max(0,previous-lag);
    if (last!==expected) throw Error('Invalid population clock');
    const slot=previous%period===phase;
    const distance=Math.abs(i*spacing-x);
    const near=slot ? full || distance<=(detailed?34:30) : detailed;
    return {near,steps:near || slot ? t-last : 0};
}
// Same 6 m/s as the kinematic walkers, only on surveyed unobstructed legs.
export function travel(pos,dest) {
    const x=dest.x-pos.x,y=dest.y-pos.y,d=Math.hypot(x,y);
    if (d<.12) return true;
    const step=Math.min(.1,d-.08);
    pos.x+=x*step/d;
    pos.y+=y*step/d;
    return false;
}
