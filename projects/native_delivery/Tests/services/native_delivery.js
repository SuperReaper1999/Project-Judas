import Contact from './subject.js';
import {console, physics, signals} from 'judas';

// A narrow sensor across the original rebound route exercises trigger phases
// independently from the authored physical dock and its impulse callback.
export default class extends Contact {
    constructor({entity}) {
        super();
        this.owner = entity;
        this.tick = 0;
        this.events = [];
        this.messages = [];
    }
    start() {
        this.token = signals.subscribe('probe');
        this.unique = this.token === signals.subscribe('probe');
        signals.subscribe('probe','ui');
    }
    onSignal(e) {
        this.messages.push([e.phase, e.sender.id, e.payload.value]);
        e.payload.value = -1;
    }
    record(name,e) {
        this.events.push([name, this.tick, e.selfBody.id, e.other.id, e.normalImpulse]);
    }
    onCollisionEnter(e) { super.onCollisionEnter(e); this.record('enter',e); }
    onCollisionStay(e) { this.record('stay',e); }
    onCollisionExit(e) { this.record('exit',e); }
    onTriggerEnter(e) { this.record('sensor enter',e); }
    onTriggerStay(e) { this.record('sensor stay',e); }
    onTriggerExit(e) { this.record('sensor exit',e); }
    fixedUpdate() {
        this.tick++;
        if (this.tick === 2 && this.owner.id === '4005') {
            const payload = {value:1};
            const stale = signals.send(this.owner,'probe',payload);
            const once = signals.unsubscribe(this.token), twice = signals.unsubscribe(this.token);
            this.token = signals.subscribe('probe');
            payload.value = 2;
            const broadcast = signals.emit('probe',payload);
            payload.value = 3;
            const ui = signals.send(this.owner,'probe',payload,'ui');
            payload.value = 4;
            this.sent = [stale.recipients,once,twice,broadcast.recipients,ui.recipients];
        }
        if (this.tick === 4 && this.owner.id === '4005') {
            const origin={x:3.5,y:-2,z:-28}, direction={x:0,y:0,z:-1}, maximum=32;
            const filter={ignored:[this.owner]}, ray={origin,direction,maximum};
            const pose={position:origin,rotation:{x:0,y:0,z:0,w:1}};
            const hits = [
                ...physics.raycastMany([ray,{...ray,maximum:1}],filter),
                ...physics.sphereCastMany([{...ray,radius:.5}],filter),
                ...physics.capsuleCastMany([{pose,direction,maximum,radius:.5,halfHeight:.5}],filter),
                physics.raycast(origin,direction,maximum,{...filter,includeSensors:true})
            ];
            this.hits = hits.map(h=>h?[h.entity.id,h.distance,h.normal.z]:null);
        }
        if (this.tick === 252) {
            console.log('SERVICE '+JSON.stringify({id:this.owner.id,events:this.events,
                messages:this.messages,sent:this.sent,unique:this.unique,hits:this.hits,skipped:signals.stats.skipped}));
        }
    }
}
