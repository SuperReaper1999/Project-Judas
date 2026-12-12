// Vehicle queries from Carnage vehicle-driver.js.
const add=(a,b)=>({x:a.x+b.x,y:a.y+b.y,z:a.z+b.z});
/** @param {import('judas').Vec3} a @param {number} s */
const mul=(a,s)=>({x:a.x*s,y:a.y*s,z:a.z*s});
/** @param {import('judas').Vec3} a @param {import('judas').Vec3} b */
const cross=(a,b)=>({x:a.y*b.z-a.z*b.y,y:a.z*b.x-a.x*b.z,z:a.x*b.y-a.y*b.x});
/** @param {import('judas').Quat} q @param {import('judas').Vec3} v */
function rotate(q,v) {
    const t=mul(cross(q,v),2);
    return add(v,add(mul(t,q.w),cross(q,t)));
}
export function wheelsOf(chassis) {
    return chassis.children.filter(child=>child.wheel);
}
export function vehicleForwardSpeed(chassis) {
    const forward=rotate(chassis.transform.rotation,{x:0,y:0,z:-1});
    const velocity=chassis.velocity;
    return forward.x*velocity.x+forward.y*velocity.y+forward.z*velocity.z;
}
