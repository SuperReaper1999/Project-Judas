import {controls} from './route.js';

export default class Clock {
    constructor() {
        this.state = {ticks: 0};
    }

    fixedUpdate() {
        this.state.ticks = this.state.ticks + 1;
        controls.frame = this.state.ticks;
    }
}
