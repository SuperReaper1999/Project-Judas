// Test route. Only the rider issues physical wheel commands.
import {signals} from 'judas';
export const properties = {
    rider: {type: 'entity', default: null},
    heading: {type: 'number', default: 15}
};
export default class {
    /** @param {import('judas').ScriptContext<{rider:import('judas').Entity|null,heading:number}>} context */
    constructor({properties}) {
        this.properties = properties;
        this.state = {tick: 0};
    }
    fixedUpdate() {
        const rider = this.properties.rider;
        if (!rider) return;
        this.state.tick++;
        if (this.state.tick === 300) signals.send(rider, 'bike.heading', this.properties.heading);
        if (this.state.tick === 600) signals.send(rider, 'bike.heading', 0);
        if (this.state.tick === 960) signals.send(rider, 'bike.brake', true);
    }
}
