import {steer as correct} from './steering.js';

export const properties = {
    lane: {type: 'number', default: -3}
};

export default class Guide {
    constructor({entity, properties}) {
        this.beacon = entity;
        this.config = properties;
        this.state = {ticks: 0, distance: 0};
    }

    start() {
        this.beacon.velocity = {x: 0, y: 0, z: -4};
    }

    fixedUpdate(dt) {
        let x = this.beacon.transform.position.x - this.config.lane;
        let z = this.beacon.transform.position.z + 21;
        let vx = this.beacon.velocity.x;
        let vz = this.beacon.velocity.z;
        this.state.ticks = this.state.ticks + 1;
        this.state.distance = Math.hypot(x, z);
        this.beacon.velocity = {
            x: vx + correct(x, vx, 4, 4) * dt,
            y: 0,
            z: vz + correct(z, vz, 4, 4) * dt
        };
    }
}
