// A level-road rider for +Y gravity-up and chassis-local -Z forward.
import {signals} from 'judas';

export const properties = {
    front: {type: 'entity', default: null},
    rear: {type: 'entity', default: null},
    assist: {type: 'boolean', default: true},
    cruiseMps: {type: 'number', default: 3.2},
    maxTurnDegPerSec: {type: 'number', default: 6},
    rearBrakeNm: {type: 'number', default: 24}
};

/** @param {import('judas').Entity|null} owner @param {string} chassisId */
function ownWheel(owner, chassisId) {
    const wheel = owner && owner.wheel;
    return wheel && wheel.settings.chassisId === chassisId ? wheel : null;
}

export default class {
    /** @param {import('judas').ScriptContext<{front:import('judas').Entity|null,rear:import('judas').Entity|null,assist:boolean,cruiseMps:number,maxTurnDegPerSec:number,rearBrakeNm:number}>} context */
    constructor({entity, properties}) {
        this.entity = entity;
        this.properties = properties;
        /** @type {{headingDeg:number|null, braking:boolean, brakeLimitNm:number}} */
        this.state = {headingDeg: null, braking: false, brakeLimitNm: 0};
    }

    start() { this.subscribe(); }
    restore() { this.subscribe(); }
    subscribe() {
        signals.subscribe('bike.heading');
        signals.subscribe('bike.brake');
    }
    /** @param {import('judas').SignalEvent} event */
    onSignal({name, payload}) {
        if (name === 'bike.heading' && typeof payload === 'number')
            this.state.headingDeg = Math.max(-20, Math.min(20, payload));
        if (name === 'bike.brake' && typeof payload === 'boolean')
            this.state.braking = payload;
    }

    fixedUpdate() {
        const front = ownWheel(this.properties.front, this.entity.id);
        const rear = ownWheel(this.properties.rear, this.entity.id);
        const frontState = front && front.state;
        const rearState = rear && rear.state;
        let steer = 0;
        let torque = 0;
        let brake = 0;
        // Keep the last limit while held across contact rebuild (including load).
        // Actual commands still drop to zero whenever either wheel is unsupported.
        if (!this.state.braking) this.state.brakeLimitNm = 0;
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
            const assistSpeed = 1.2;
            if (this.state.braking) {
                brake = Math.max(0, Math.min(32, this.properties.rearBrakeNm));
                // Leave some of the rear tyre's friction circle for cornering.
                // Release quickly on a skid, then squeeze back toward the request.
                const previous = this.state.brakeLimitNm;
                if (this.properties.assist && speed > assistSpeed && previous > 0) {
                    const grip = rearState.gripUtilization;
                    let limit = previous;
                    if (rearState.slipRatio < -.06) limit *= .5;
                    else if (grip > .95) limit *= .85;
                    else if (grip < .85) limit += 1; // N·m per 60 Hz tick
                    brake = Math.min(brake, limit);
                }
                this.state.brakeLimitNm = brake;
            } else {
                const cruise = Math.max(2.5, Math.min(9, this.properties.cruiseMps));
                torque = Math.max(-20, Math.min(28, 18 * (cruise - speed)));
            }
            if (this.properties.assist && speed > assistSpeed) {
                // A right lean lowers local +X. Steer into it to move the tyre support under the frame.
                const lean = Math.atan2(-2 * (q.x * q.y + q.w * q.z), 1 - 2 * (q.x * q.x + q.z * q.z));
                const w = this.entity.angularVelocity;
                const rollRate = w.x * fx + w.y * fy + w.z * fz;
                let turnAcceleration = 0;
                if (typeof this.state.headingDeg === 'number') {
                    const heading = Math.atan2(fx, -fz);
                    const error = this.state.headingDeg * Math.PI / 180 - heading;
                    const limit = Math.max(0, Math.min(8, this.properties.maxTurnDegPerSec)) * Math.PI / 180;
                    const yawRate = Math.max(-limit, Math.min(limit, 0.6 * Math.atan2(Math.sin(error), Math.cos(error))));
                    // Bring in the requested heading over the first 1 m/s of assistance.
                    const turnBlend = Math.min(1, speed - assistSpeed);
                    turnAcceleration = speed * yawRate * turnBlend;
                }
                // Bank for the requested curve; the roll loop steers under that target lean.
                const targetLean = Math.atan(turnAcceleration / 9.81);
                // The steering conversion divides by speed squared. At walking pace
                // the full cruise gain overcorrects the previous tick's roll rate
                // and alternates between opposite locks. Keep lean feedback active.
                const rollGain = Math.min(2, .75 * speed);
                const lateralAcceleration = turnAcceleration + 18 * (lean - targetLean) + rollGain * rollRate;
                const angle = -Math.atan(1.4 * lateralAcceleration / (speed * speed));
                steer = Math.max(-0.55, Math.min(0.55, angle));
            }
        }
        // Commands are held by the native wheels, so actively release each surviving channel.
        if (front) front.set({steeringAngle: steer});
        if (rear) rear.set({driveTorque: torque, brakeTorque: brake});
    }
}
