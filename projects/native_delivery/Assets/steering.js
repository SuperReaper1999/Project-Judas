// Damped lateral correction shared by delivery controllers.
export function steer(offset, speed, stiffness, damping) {
    return -stiffness * offset - damping * speed;
}
