import Original, {properties} from './subject.js';
import {entity,console} from 'judas';
export {properties};

export default class extends Original {
    update(dt) {
        super.update(dt);
        if (!dt) return;
        this.tick = (this.tick || 0) + 1;
        if (this.tick === 1) {
            const emitter = this.emitters[0], errors = [];
            const before = emitter.particles;
            try { emitter.setParticles({restitution:-1}); } catch(e) { errors.push(e.name); }
            try { emitter.controlParticles('missing'); } catch(e) { errors.push(e.name); }
            const accepted = emitter.setParticles({restitution:before.restitution});
            console.log('SERVICE '+JSON.stringify({kind:this.kind,errors,accepted,
                emitters:this.emitters.map(e=>e.id),receivers:this.receivers.map(r=>r.id)}));
        }
        if ([60,86,120].includes(this.tick)) {
            console.log('SERVICE '+JSON.stringify({tick:this.tick,kind:this.kind,paused:this.state.paused,
                count:this.state.count,weight:this.state.weight,cells:Object.keys(this.state.cells).length,
                friction:entity('100').physicalMaterial.friction}));
        }
    }
}
