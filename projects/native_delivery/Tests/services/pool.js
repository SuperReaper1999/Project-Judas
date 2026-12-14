import Swimmer from './subject.js';
import {console,world} from 'judas';

export default class extends Swimmer {
    fixedUpdate(dt) {
        super.fixedUpdate(dt);
        const tick = this.tick = (this.tick || 0) + 1;
        const pool = world.entity('2');
        if (tick === 2) {
            const errors = [];
            for (const settings of [{density:NaN},{flow:{x:0}},{waveSpeeed:2}]) {
                try { errors.push(pool.setBasicWater(settings)); } catch(e) { errors.push(e.name); }
            }
            this.original = pool.basicWater;
            const edited = pool.setBasicWater({flow:{x:1,y:0,z:-2},density:980,opacity:.5});
            const copy = pool.basicWater;
            copy.density = 100;
            console.log('SERVICE '+JSON.stringify({errors,edited,absent:this.entity.basicWater===null,
                refused:this.entity.setBasicWater({opacity:.5}),original:this.original.density}));
        } else if (tick === 12) {
            const {flow,density,opacity} = pool.basicWater;
            const reset = pool.setBasicWater(this.original);
            console.log('SERVICE '+JSON.stringify({flow,density,opacity,reset,after:pool.basicWater.density}));
        }
    }
}
