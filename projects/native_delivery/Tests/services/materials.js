import {world,console} from 'judas';

// Both instances run in the exported game. The first connection fails from
// actual mount motion. The second cut has a distinct, explicit cause.
export default class {
    constructor({entity}) {
        this.entity = entity;
        this.state = {tick:0};
    }
    start() {
        this.panel = this.entity.id === '3';
        if (this.panel) {
            this.material = this.entity.deformable;
            this.power = world.entity('4').powertrain;
            this.mount = world.entity('2');
        } else this.block = this.entity.fracture;
    }
    restore() {
        this.start();
        this.inspect('restore');
    }
    report(event,data) {
        console.log('SERVICE '+JSON.stringify({event,tick:this.state.tick,id:this.entity.id,data}));
    }
    onFracture(e) { this.report('cut',e); }
    onAttachmentFailure(e) { this.report('failure',e); }
    inspect(phase) {
        if (this.panel) {
            const attachment = this.material.state.attachments[0];
            this.report(phase,[attachment.released,attachment.active,this.power.state.links[0].connected,
                               this.material.state.panel.stiffness]);
        } else {
            const state = this.block.state;
            this.report(phase,[state.revision,state.interfaces[0].cause,state.parts.map(p=>p.component)]);
        }
    }
    fixedUpdate() {
        const tick = ++this.state.tick;
        if (this.panel) {
            if (tick === 1) {
                const errors = [];
                try { this.material.setPanelMaterial({stiffness:-1}); } catch(e) { errors.push(e.name); }
                try { this.material.attach('patch',{kind:'body',target:this.mount,forceLimit:NaN}); }
                catch(e) { errors.push(e.name); }
                this.material.setPanelMaterial({stiffness:2500,yieldMoment:90,hardening:100});
                this.material.attach('patch',{kind:'body',target:this.mount,forceLimit:1});
                this.report('setup',errors);
            } else if (tick === 2) {
                this.inspect('connected');
                this.mount.velocity = {x:1,y:0,z:0};
            } else if (tick === 5) {
                this.power.set({links:[{name:'coupling',enabled:true}]});
            }
        } else if (tick === 4) {
            const f = this.block, s = f.state, key = s.interfaces[0].key;
            this.report('request',[key,s.revision,f.release(key,s.revision+1),f.release(key,s.revision)]);
        } else if (tick === 6) {
            const f = this.block, s = f.state;
            this.report('again',f.release(s.interfaces[0].key,s.revision));
        }
        if (tick === 8) this.inspect('result');
    }
}
