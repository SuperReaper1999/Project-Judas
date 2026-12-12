import {V, add, mul, length as distance} from './vectors.js';
import {input, signals, world} from 'judas';
import {stops, profiles, controls} from './route.js';
import {steer as correct} from './steering.js';

export const properties = {
    lane: {type: 'number', default: -3}
};

export default class Guide {
    constructor({entity, properties}) {
        this.beacon = entity;
        this.config = properties;
        this.state = {ticks: 0, distance: 0, impact: 0, sender: 0, parcelSpeed: 0};
    }

    onSignal({senderId, payload}) {
        this.state.impact = payload.closing;
        this.state.sender = Number(senderId);
    }

    start() {
        signals.subscribe('yard.contact');
        this.beacon.velocity = {x: 0, y: 0, z: -4};
    }

    restore() {
        signals.subscribe('yard.contact');
    }

    fixedUpdate(dt) {
        let target = stops.find(s => s.active === true && s.name === 'Checkpoint');
        let profile = profiles.findIndex(p => p.id === target.tuning);
        let gains = profiles[profile].gains;
        let shift = input.held('jump') ? controls.lane : 0;
        this.state.parcelSpeed = world.entity('4003').velocity.z;
        let correction = this.state.sender === 4005 ? this.state.impact * 0.001 : 0;
        let x = this.beacon.transform.position.x - this.config.lane - shift - correction - target.position[0];
        let z = this.beacon.transform.position.z - target.position[2];
        let vx = this.beacon.velocity.x;
        let vz = this.beacon.velocity.z;
        this.state.ticks = this.state.ticks + 1;
        this.state.distance = distance(V(x, 0, z));
        let acceleration = V(correct(x, vx, gains.spring, gains.drag), 0,
            correct(z, vz, gains.spring, gains.drag));
        let next = add(V(vx, 0, vz), mul(acceleration, dt));
        this.beacon.velocity = {
            x: next.x,
            y: 0,
            z: next.z
        };
    }
}
