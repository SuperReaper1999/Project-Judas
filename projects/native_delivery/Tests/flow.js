// Read the bundled data modules unchanged and expose each branch in the trace.
import citizen from './citizen.js';
import guard from './guard.js';
import resident from './resident.js';
import layout from './layout.js';
import geography from './geography.js';

export default class {
    constructor({entity}) {
        this.entity = entity;
        this.state = {ticks:0, total:0};
    }
    fixedUpdate(dt) {
        this.state.ticks += 1;
        this.state.total = 0;
        if (this.state.ticks < 12) {
            for (const action of citizen.actions) {
                if (action.weight > 1) this.state.total += action.weight;
                else this.state.total -= action.weight;
            }
        } else if (this.state.ticks < 24) {
            for (const coordinate of geography.origin) this.state.total += coordinate;
            this.state.total *= guard.interval;
        } else {
            const values = new Int32Array([1,2,3]);
            for (const item of values) {
                this.state.total += item;
                values[2] = 7;
            }
            this.state.total += layout.bounds.minX;
            this.state.total -= resident.interval;
        }
        this.entity.velocity = {x:this.state.total,y:0,z:0};
    }
}
