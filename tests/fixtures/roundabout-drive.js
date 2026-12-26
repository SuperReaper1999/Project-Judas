import {console, input, physics, world} from 'judas';
import {chaseVehicle, driveVehicle, vehicleForwardSpeed, wheelsOf} from './vehicle-driver.js';
// ROUNDABOUT_ROUTE_DATA

const clamp = (x, lo, hi) => Math.max(lo, Math.min(hi, x));

// Project onto the exported movement, then aim farther along it. The lookahead
// rounds its right-angle entry/exit corners using steering and pedal input.
function targetAhead(route, position) {
    let nearest = Infinity, along = 0;
    for (let i = 1; i < route.length; ++i) {
        const a = route[i - 1], b = route[i];
        const dx = b.x - a.x, dz = b.z - a.z;
        const length = b.s - a.s;
        const t = clamp(((position.x - a.x) * dx + (position.z - a.z) * dz) / (length * length), 0, 1);
        const dist = Math.hypot(a.x + t * dx - position.x, a.z + t * dz - position.z);
        if (dist < nearest) {
            nearest = dist;
            along = a.s + t * length;
        }
    }
    const ahead = along + 2.8;
    const last = route[route.length - 1];
    if (ahead >= last.s) return last;
    const i = route.findIndex(p => p.s >= ahead);
    const a = route[i - 1], b = route[i], t = (ahead - a.s) / (b.s - a.s);
    return {x: a.x + t * (b.x - a.x), z: a.z + t * (b.z - a.z)};
}

export default class {
    constructor() {
        this.state = {tick: 0, route: '', done: false};
    }

    probeDeck() {
        const car = world.entity('100');
        const probe = (x, z) => physics.raycast({x, y: centre.y + 3, z}, {x: 0, y: -1, z: 0}, 6, {ignored: [car]});
        const island = probe(centre.x, centre.z);
        const deck = probe(centre.x + islandRadius + .5, centre.z);
        if (island?.entityId !== owner || deck?.entityId !== owner ||
            Math.abs(island.point.y - deck.point.y - .18) > .001 ||
            Math.abs(deck.point.y - centre.y) > .001) throw Error('Roundabout island or deck height');
        console.log('CIRCLE DECK ' + JSON.stringify([island.point.y, deck.point.y]));
    }

    start() { this.probeDeck(); }

    restore() {
        this.probeDeck();
        console.log('CIRCLE RESTORE ' + JSON.stringify(this.state));
    }

    fixedUpdate() {
        const car = world.entity('100'), position = car.transform.position;
        const tick = ++this.state.tick;
        if (tick < 30) {
            if (input.pressed('select_1')) this.state.route = 'east';
            if (input.pressed('select_2')) this.state.route = 'north';
        }
        const route = routes[this.state.route];
        if (!route) {
            driveVehicle(car, input.axis('vehicle_throttle'), -input.axis('vehicle_steer'),
                         input.held('vehicle_brake') ? 450 : 0);
            return;
        }

        const q = car.transform.rotation;
        const forwardX = -2 * (q.x * q.z + q.w * q.y);
        const forwardZ = 2 * (q.x * q.x + q.y * q.y) - 1;
        const speed = vehicleForwardSpeed(car);
        const target = targetAhead(route.points, position);
        const error = Math.atan2(target.x - position.x, position.z - target.z) - Math.atan2(forwardX, -forwardZ);
        const steer = -clamp(2.4 * Math.atan2(Math.sin(error), Math.cos(error)), -1, 1);
        const exit = route.points[route.points.length - 1];
        const remaining = (exit.x - position.x) * route.out[0] + (exit.z - position.z) * route.out[2];
        if (remaining < 3.5) this.state.done = true;
        const driving = tick >= 30 && !this.state.done;
        driveVehicle(car, driving ? clamp(.35 + .18 * (4 - speed), .05, .65) : 0,
                     steer, driving ? clamp((speed - 4) * 65, 0, 180) : 600);

        if (tick >= 30) {
            const contacts = wheelsOf(car).map(w => w.wheel.state);
            const supported = contacts.filter(c => c.contact && c.contactEntityId === owner &&
                                                    Math.abs(c.point.y - centre.y) < .004);
            const closest = Math.min(...supported.map(c => Math.hypot(c.point.x - centre.x, c.point.z - centre.z)));
            console.log('CIRCLE DRIVE ' + JSON.stringify([tick, this.state.route, position.x, position.y, position.z,
                forwardX, forwardZ, speed, steer, supported.length, closest, this.state.done,
                Math.min(...contacts.map(c => c.normalForce))]));
        }
    }

    presentationUpdate() { chaseVehicle(world.entity('100')); }
}
