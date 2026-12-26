// A level-road rider for +Y gravity-up and chassis-local -Z forward.
export const properties = {
    front: {type: 'entity', default: null},
    rear: {type: 'entity', default: null},
    assist: {type: 'boolean', default: true}
};

/** @param {import('judas').Entity|null} owner @param {string} chassisId */
function ownWheel(owner, chassisId) {
    const wheel = owner && owner.wheel;
    return wheel && wheel.settings.chassisId === chassisId ? wheel : null;
}

export default class {
    /** @param {import('judas').ScriptContext<{front:import('judas').Entity|null,rear:import('judas').Entity|null,assist:boolean}>} context */
    constructor({entity, properties}) {
        this.entity = entity;
        this.properties = properties;
    }

    fixedUpdate() {
        const front = ownWheel(this.properties.front, this.entity.id);
        const rear = ownWheel(this.properties.rear, this.entity.id);
        const frontState = front && front.state;
        const rearState = rear && rear.state;
        let steer = 0;
        let torque = 0;
        if (front && rear && front.id !== rear.id &&
            frontState && frontState.contact && frontState.normalForce > 0 &&
            rearState && rearState.contact && rearState.normalForce > 0) {
            const q = this.entity.transform.rotation;
            // Rotate chassis-local forward into world space to measure speed and roll rate.
            const fx = -2 * (q.x * q.z + q.w * q.y);
            const fy = -2 * (q.y * q.z - q.w * q.x);
            const fz = 2 * (q.x * q.x + q.y * q.y) - 1;
            const v = this.entity.velocity;
            const speed = v.x * fx + v.y * fy + v.z * fz;
            torque = Math.max(-20, Math.min(28, 18 * (3.2 - speed)));
            if (this.properties.assist && speed > 1.2) {
                // A right lean lowers local +X. Steer into it to move the tyre support under the frame.
                const lean = Math.atan2(-2 * (q.x * q.y + q.w * q.z), 1 - 2 * (q.x * q.x + q.z * q.z));
                const w = this.entity.angularVelocity;
                const rollRate = w.x * fx + w.y * fy + w.z * fz;
                const lateralAcceleration = 18 * lean + 2 * rollRate;
                const angle = -Math.atan(1.4 * lateralAcceleration / (speed * speed));
                steer = Math.max(-0.55, Math.min(0.55, angle));
            }
        }
        // Commands are held by the native wheels, so actively release each surviving channel.
        if (front) front.set({steeringAngle: steer});
        if (rear) rear.set({driveTorque: torque});
    }
}
