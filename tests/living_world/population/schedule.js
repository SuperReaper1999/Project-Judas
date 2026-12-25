// One fixed slot per settlement. Change owner only when its local clock is current.
export const count=3, spacing=72, speed=.5;
export function schedule(i,t,x,detailed,full,last) {
    const slot=(t-1)%count===i;
    const distance=Math.abs(i*spacing-x);
    const near=slot ? full || distance<=(detailed?34:30) : detailed;
    const steps=near || slot ? t-last : 0;
    if (!Number.isSafeInteger(last) || last<0 || t<=last || t-last>count ||
        (detailed && last!==t-1)) throw Error('Invalid population clock');
    return {near,steps};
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
