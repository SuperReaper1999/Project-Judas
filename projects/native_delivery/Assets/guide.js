import {input} from 'judas';
import {stops, profiles, controls} from './route.js';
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
        let target = stops.find(s => s.active === true && s.name === 'Checkpoint');
        let profile = profiles.findIndex(p => p.id === target.tuning);
        let gains = profiles[profile].gains;
        let shift = input.held('jump') ? controls.lane : 0;
        let x = this.beacon.transform.position.x - this.config.lane - shift - target.position[0];
        let z = this.beacon.transform.position.z - target.position[2];
        let vx = this.beacon.velocity.x;
        let vz = this.beacon.velocity.z;
        this.state.ticks = this.state.ticks + 1;
        this.state.distance = Math.hypot(x, z);
        this.beacon.velocity = {
            x: vx + correct(x, vx, gains.spring, gains.drag) * dt,
            y: 0,
            z: vz + correct(z, vz, gains.spring, gains.drag) * dt
        };
    }
}
