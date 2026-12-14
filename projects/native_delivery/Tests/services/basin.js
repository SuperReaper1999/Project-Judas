import Swimmer from './subject.js';
import {console,world} from 'judas';

export default class extends Swimmer {
    fixedUpdate(dt) {
        super.fixedUpdate(dt);
        const tick = this.tick = (this.tick || 0) + 1;
        if (![3,7,8,14,21].includes(tick)) return;
        const active = world.entity('2').gridWater, water = world.entity('903').gridWater;
        const state = water.state;
        const accepted = tick === 3 || tick === 14 ? [water,active].map(w=>w.setSimulationSuspended(tick===3))
            : tick === 7 ? water.impulse({x:100,y:1,z:0},{x:0,y:1,z:0},.6) : null;
        console.log('SERVICE '+JSON.stringify({tick,accepted,active:!active.state.simulationSuspended,
            suspended:state.simulationSuspended,pausedCost:state.simulationSuspended ?
                [state.simulationMs,state.solverMs,state.pressureMs] : null}));
    }
}
