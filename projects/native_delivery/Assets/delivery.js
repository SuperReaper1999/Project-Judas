import {input as controlsInput} from 'judas';
import {controls} from './route.js';
import {steer} from './steering.js';

export const properties = {
    stiffness: {type: 'number', default: 4},
    damping: {type: 'number', default: 6}
};

export default class Delivery {
    constructor({entity, properties}) {
        this.parcel = entity;
        this.tuning = properties;
        this.state = {elapsed: 0, checkpoint: 0, done: 0, steering: {offset: 0, ticks: 0}};
    }

    start() {
        this.parcel.velocity = {x: 0, y: 0, z: -12};
    }

    fixedUpdate(dt) {
        if (controlsInput.pressed('jump')) {
            controls.lane = controlsInput.axis('move_x');
        }
        if (controlsInput.released('jump')) {
            controls.lane = 0;
        }
        let x = this.parcel.transform.position.x;
        let z = this.parcel.transform.position.z;
        let sideways = this.parcel.velocity.x;
        let speed = Math.hypot(Math.hypot(sideways, this.parcel.velocity.y), this.parcel.velocity.z);
        let lateral = x < 0 ? -x : x;
        if (this.state.done === 0) {
            let running = 0 < this.state.elapsed ? 1 : (.2 < speed ? 1 : 0);
            this.state.elapsed = this.state.elapsed + running * dt;
        }
        if (lateral < 9.2) {
            if (-23 < z) {
                if (z < -20) {
                    this.state.checkpoint = 1;
                }
            }
        }
        if (this.state.checkpoint === 1) {
            if (lateral < 4) {
                if (-62 < z) {
                    if (z < -46) {
                        if (speed < .4) {
                            this.state.done = 1;
                        }
                    }
                }
            }
        }

        // Steer toward the centreline without overriding forward contact.
        this.state.steering.offset = x;
        this.state.steering.ticks = this.state.steering.ticks + 1;
        let acceleration = steer(this.state.steering.offset, sideways,
                                 this.tuning.stiffness, this.tuning.damping);
        this.parcel.velocity = {
            x: sideways + acceleration * dt,
            y: this.parcel.velocity.y,
            z: this.parcel.velocity.z
        };
    }
}

// From Carnage workshop.js. Keep the authored function intact.
export function walkSupports(live, starts, parents, need, dropped) {
    let n = 0;
    for (let i = 0; i < live.length; i++) {
        if (live[i] === 1) {
            let end = starts[i + 1];
            if (starts[i] < end) {
                let count = 0;
                for (let j = starts[i]; j < end; j++) {
                    if (live[parents[j]] === 1) {
                        count++;
                    }
                }
                if (count < need[i]) {
                    live[i] = 0;
                    dropped[n] = i;
                    n++;
                }
            }
        }
    }
    return n;
}

// From Carnage vehicle-driver.js. Keep the authored function intact.
export function resolveVehiclePedals(state,throttle,speed,brakeHeld=false) {
    const direction=Math.abs(throttle)>.05?Math.sign(throttle):0;
    if(!direction)state.brakingDirection=0;
    if(direction&&direction*speed<-.2)state.brakingDirection=direction;
    const opposing=direction!==0&&state.brakingDirection===direction;
    return {drive:brakeHeld||opposing?0:throttle,brake:brakeHeld?1:opposing?Math.abs(throttle):0};
}
