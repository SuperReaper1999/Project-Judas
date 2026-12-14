import Original from './subject.js';
export {properties} from './subject.js';
import {console} from 'judas';

export default class extends Original {
    fixedUpdate(dt) {
        super.fixedUpdate(dt);
        this.step = (this.step || 0) + 1;
        const player = this.actor.animation;
        if (this.step === 5) {
            const errors = [];
            for (const run of [()=>player.play('Missing'),()=>player.seek(-1),
                               ()=>player.rootMotion('Walk',0,NaN)]) {
                try { run(); } catch(e) { errors.push(e.name); }
            }
            const motion = player.rootMotion('Walk',0,.25,true).translation;
            const playback = [player.stop(), !player.playing, player.play('Idle'),
                player.pause(), !player.playing, player.seek(.125), player.time, player.resume()];
            console.log('SERVICE '+JSON.stringify({errors,playback,motion}));
        }
        if ([50,160,227,273].includes(this.step)) {
            const s = this.state;
            console.log('SERVICE '+JSON.stringify({step:this.step,clip:player.info.clip,
                footsteps:s.footsteps,strikes:s.strikes,interactions:s.interactions,
                last:s.last,targetZ:this.target.transform.position.z,sample:player.sample.motion.translation}));
        }
    }
}
