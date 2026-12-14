import Original from './subject.js';
import {AISenses,AITargetReservations,console} from 'judas';

export default class extends Original {
    fixedUpdate(dt) {
        super.fixedUpdate(dt);
        this.step = Math.round(this.state.time * 60);
        if (this.step === 2) {
            const a = new AITargetReservations(), b = new AITargetReservations();
            const key = 'food:west', errors = [];
            const claims = [a.acquire(key),b.available(key),b.acquire(key),a.release(key),b.acquire(key)];
            try { a.acquire(key,-1); } catch(e) { errors.push(e.name); }
            b.releaseAll();
            claims.push(a.available(key));
            a.dispose();
            b.dispose();
            const senses = new AISenses({interval:.25,maxResults:8});
            const p = this.actors.citizen.transform.position;
            try { senses.sample(p,-1); } catch(e) { errors.push(e.name); }
            const options = {planar:true,includeSensors:true};
            const first = senses.sample(p,30,options), second = senses.sample(p,30,options);
            senses.dispose();
            console.log('SERVICE '+JSON.stringify({claims,errors,targets:first.targets.map(x=>x.entityId),
                cached:[first.cached,second.cached]}));
        }
        if ([12,90,180,360].includes(this.step)) {
            const results = {};
            for (const key of ['guard','citizen']) {
                const brain = this.brains[key];
                results[key] = {action:brain.inspection.selected?.action,position:this.actors[key].transform.position};
            }
            console.log('SERVICE '+JSON.stringify({step:this.step,results,damage:this.state.damage,
                meals:this.state.meals,shelters:this.state.shelters}));
        }
    }
}
