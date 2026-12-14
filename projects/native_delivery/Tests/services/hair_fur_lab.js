import Showcase from './subject.js';
import {console,world,weather} from 'judas';

export default class extends Showcase {
    fixedUpdate(dt) {
        super.fixedUpdate(dt);
        const tick = this.tick = (this.tick || 0) + 1;
        const region = world.entity('50').weather, origin = {x:1,y:0,z:2};
        if (tick === 2) {
            const errors = [];
            for (const change of [()=>region.transition({gust:NaN}),()=>region.transition({unknown:1}),
                     ()=>region.transition({},-1),()=>region.strike({x:0,y:NaN,z:0})]) {
                try { errors.push(change()); } catch(e) { errors.push(e.name); }
            }
            const first = weather.sample(origin);
            const old = weather.quality;
            weather.quality = 0;
            const same = first.wind.x === weather.sample(origin).wind.x;
            weather.quality = old;
            const current = region.state.current.wind;
            const accepted = region.transition({rain:.5,wind:{x:4,y:0,z:0},gust:0},.1);
            console.log('SERVICE '+JSON.stringify({errors,same,valid:region.valid,current,accepted,
                strike:region.strike(origin),outside:world.entity('3').weather===null}));
        } else if (tick === 20) {
            const state = region.state;
            const sample = weather.sample(origin);
            region.enabled = false;
            const disabled = !region.enabled;
            region.enabled = true;
            console.log('SERVICE '+JSON.stringify({disabled,enabled:region.enabled,wind:state.current.wind,
                rain:state.current.rain,sequence:state.lightningSequence,position:state.lightningPosition,
                sample:sample.wind}));
        }
    }
}
