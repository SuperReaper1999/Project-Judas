// The first 120 ticks settle the comparison room. The door tour starts on
// tick 121. In the four stationary views an M edge starts the enabled loads.
import {world, input, profiler} from 'judas';

export const properties = {
    tour: {type:'boolean', default:false},
    lamps: {type:'boolean', default:false},
    cargo: {type:'number', default:0}
};

export default class {
    constructor({properties}) {
        this.props = properties;
        this.state = {tick:0, active:false, age:0};
    }
    start() {
        this.lamps = [];
        this.boxes = [];
        if (this.props.lamps) {
            for (let i=0; i<4; ++i) this.lamps.push(world.entity(String(100+i)));
        }
        for (let i=0; i<this.props.cargo; ++i) this.boxes.push(world.entity(String(200+i)));
    }
    restore() { this.start(); }
    update() {
        if (input.pressed('move_rig')) this.state.active = true;
    }
    fixedUpdate() {
        ++this.state.tick;
        if (!this.state.active) return;
        const age = this.state.age++;
        // The same two guides travel whether or not the bay contains active
        // cargo. The other two lamps stay fixed to expose cache invalidation.
        const offset = 1.35 * Math.sin((age+1) * Math.PI/60);
        for (let i=0; i<this.lamps.length; i+=2) {
            const lamp = this.lamps[i], pose = lamp.transform;
            pose.position = {x:(i===0 ? -2.6 : 2.6) + offset, y:4.1, z:i===0 ? 3 : -3};
            lamp.transform = pose;
        }
        // Six staggered groups receive a vertical impulse every half-second.
        // All return through gravity and ordinary floor contact.
        if (age%5 === 0) {
            for (let i=(age%30)/5; i<this.boxes.length; i+=6)
                this.boxes[i].applyImpulse({x:0, y:1.8, z:0});
        }
        profiler.counter('Hall drive ticks', this.state.age, 'latest');
    }
    presentationUpdate() {
        let position = {x:0, y:3.35, z:7.25}, pitch = -.34, yaw = 0;
        if (this.props.tour) {
            // Walk the 4 m wide central aisle, through the loading door (z=8)
            // and then the stockroom door (z=0). Turn to inspect the shelves.
            const t = Math.min(1, Math.max(0, (this.state.tick-120)/180));
            position = {x:.55*Math.sin(t*Math.PI*2), y:1.7, z:15-19*t};
            pitch = -.06;
            yaw = .33*Math.sin(t*Math.PI*3) + 1.05*Math.max(0, (t-.8)*5);
        }
        const c = Math.cos(pitch/2), s = Math.sin(pitch/2);
        const a = Math.cos(yaw/2), b = Math.sin(yaw/2);
        world.setView({position, rotation:{w:a*c, x:a*s, y:b*c, z:-b*s}}, 70, {near:.06, far:180});
    }
    destroy() { world.clearView(); }
}
