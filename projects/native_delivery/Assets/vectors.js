// Local offsets and steering corrections use the same vector convention.
export const V = (x = 0, y = 0, z = 0) => ({x, y, z});
export const add = (a, b) => V(a.x + b.x, a.y + b.y, a.z + b.z);
export const mul = (a, s) => V(a.x * s, a.y * s, a.z * s);
export const length = a => Math.hypot(a.x, a.y, a.z);
