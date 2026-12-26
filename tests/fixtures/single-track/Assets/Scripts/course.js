// Test route. Only the rider issues physical wheel commands.
import {signals} from 'judas';
export const properties = {
    rider: {type: 'entity', default: null},
    heading: {type: 'number', default: 15},
    delayTicks: {type: 'number', default: 0}
};
export default class {
    /** @param {import('judas').ScriptContext<{rider:import('judas').Entity|null,heading:number,delayTicks:number}>} context */
    constructor({properties}) {
        this.properties = properties;
        this.state = {tick: 0};
    }
    fixedUpdate() {
        const rider = this.properties.rider;
        if (!rider) return;
        this.state.tick++;
        const courseTick = this.state.tick - this.properties.delayTicks;
        if (this.state.tick === 1 && this.properties.delayTicks > 0) signals.send(rider, 'bike.heading', 0);
        if (courseTick === 300) signals.send(rider, 'bike.heading', this.properties.heading);
        if (courseTick === 600) signals.send(rider, 'bike.heading', 0);
        if (courseTick === 960) signals.send(rider, 'bike.brake', true);
    }
}
