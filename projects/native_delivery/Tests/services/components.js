import {world,console} from 'judas';

export default class {
    constructor({entity}) {
        this.entity = entity;
        this.tick = 0;
    }
    start() {
        this.sheet = this.entity.id === '3';
        if (this.sheet) {
            this.patch = this.entity.deformable;
            this.power = world.entity('4').powertrain;
        } else this.block = this.entity.fracture;
    }
    fixedUpdate() {
        const tick = ++this.tick;
        const force = {x:0,y:0,z:.01};
        const d = this.patch, p = this.power, f = this.block;
        if (tick === 1 && this.sheet) {
            const hit = d.raycast({x:.01,y:.16,z:1},{x:0,y:0,z:-1},2);
            const miss = d.raycast({x:2,y:0,z:1},{x:0,y:0,z:-1},2);
            const errors = [];
            for (const change of [()=>d.setMaterial({airDrag:NaN}),()=>d.impulse({x:0})]) {
                try { errors.push(change()); } catch(e) { errors.push(e.name); }
            }
            d.enabled = false;
            p.enabled = false;
            const paused = [d.enabled,p.enabled];
            d.enabled = true;
            p.enabled = true;
            const setup = [d.valid,d.enabled,p.enabled,d.setMaterial({airDrag:.3}),d.release('patch'),
                d.release('absent'),d.force(force,'top'),d.impulse(force),d.impulseAt(hit.location,force)];
            console.log('SERVICE '+JSON.stringify({errors,paused,setup,distance:hit.distance,miss}));
        } else if (tick === 2 && !this.sheet) {
            const rev = f.state.revision;
            const loads = [f.valid,f.force(0,force),f.impulse(1,force),f.impulse(99,force)];
            console.log('SERVICE '+JSON.stringify({rev,loads,stale:f.remove(1,rev+1),remove:f.remove(1,rev)}));
        } else if (tick === 6 && !this.sheet) {
            const state = f.state;
            console.log('SERVICE '+JSON.stringify({rev:state.revision,parts:state.parts.map(x=>x.removed),
                again:f.remove(1,state.revision),gone:f.force(1,force),survives:f.force(0,force)}));
        } else if (tick === 9 && this.sheet) {
            console.log('SERVICE '+JSON.stringify({reset:d.reset(),valid:d.valid,enabled:d.enabled}));
        }
    }
}
