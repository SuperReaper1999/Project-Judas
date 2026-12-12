import {wheelsOf, vehicleForwardSpeed} from './axles.js';
import {V, add, mul, length as distance} from './vectors.js';
import {walkSupports, resolveVehiclePedals} from './delivery.js';
import {input, signals, world} from 'judas';
import {stops, profiles, controls, rig} from './route.js';
import {steer as correct} from './steering.js';

export const properties = {
    lane: {type: 'number', default: -3}
};

export default class Guide {
    constructor({entity, properties}) {
        this.beacon = entity;
        this.config = properties;
        this.state = {ticks: 0, distance: 0, impact: 0, sender: 0, parcelSpeed: 0, pedals: {brakingDirection: 0}, dropped: 0};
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
        let chassis = world.entity('4010');
        let wheels = wheelsOf(chassis);
        let linked = wheelsOf(world.entity('4020'));
        let direct = world.entity(rig.wheels[0]);
        let mount = direct.wheel ? direct.wheel.settings.mount.z : 0;
        let front = Math.min(...wheels.map(w=>w.wheel?.settings.mount.z??Infinity));
        let speed = vehicleForwardSpeed(chassis);
        // Expose each query independently in the harness velocity channel.
        let tick = this.state.ticks;
        let probe = tick < 4 ? Number(wheels[tick].id) - 4010 :
            tick === 4 ? wheels.length : tick === 5 ? linked.length :
            tick === 6 ? front : tick === 7 ? speed : tick === 8 ? mount :
            tick === 9 ? chassis.children.length : tick === 10 || tick === 100 ? controls.frame : 0;
        let target = stops.find(s => s.active === true && s.name === 'Checkpoint');
        let profile = profiles.findIndex(p => p.id === target.tuning);
        let gains = profiles[profile].gains;
        this.state.parcelSpeed = world.entity('4003').velocity.z;
        let pedals = resolveVehiclePedals(this.state.pedals, controls.lane, this.state.parcelSpeed, false);
        let shift = input.held('jump') ? pedals.drive + pedals.brake : 0;

        // A rebound releases the root of a two-link support chain.
        let live = new Int32Array([1, 1, 1]);
        live[0] = this.state.sender === 4005 ? 0 : 1;
        let starts = new Int32Array([0, 0, 1, 2]);
        let parents = new Int32Array([0, 1]);
        let need = new Int32Array([0, 1, 1]);
        let dropped = new Int32Array(3);
        let count = walkSupports(live, starts, parents, need, dropped);
        this.state.dropped = count;
        let correction = count === 2 && dropped[1] === 2 ? this.state.impact * 0.001 : 0;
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
            y: probe,
            z: next.z
        };
    }
}
