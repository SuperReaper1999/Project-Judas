import Original from './subject.js';
import {crates} from './registry.js';
import {world,scenes,saves,console} from 'judas';

// Reuse the lesson's actual registry and crate push. A stale handle must not
// resolve after unload, while the persistent key must resolve after re-entry.
export default class extends Original {
    fixedUpdate(dt) {
        super.fixedUpdate(dt);
        this.tick = (this.tick || 0) + 1;
        if (this.tick === 2) {
            const errors = [];
            try { scenes.requestRegion('unknown'); } catch(e) { errors.push(e.name); }
            const interest = scenes.setInterest('probe',{x:-999,y:0,z:0},{load:1,retain:2});
            scenes.removeInterest('probe');
            this.token = scenes.requestRegion('yard',{preload:true});
            console.log('SERVICE '+JSON.stringify({errors,interest,activate:scenes.activateRegion(this.token)}));
        }
        if (this.tick === 7) {
            this.yard = scenes.resolveRegionEntity('yard','10');
            this.key = saves.reference(this.yard);
            const crate = crates.get(this.yard.id);
            crate.push({x:1,z:0});
            const root = world.entity('200'), original = scenes.owner(root);
            const transfer = [scenes.adopt(root,'yard'),scenes.owner(root),scenes.adopt(root),scenes.owner(root)];
            console.log('SERVICE '+JSON.stringify({state:scenes.regionStatus(this.token).state,
                active:scenes.streamingStats.active,key:this.key,owner:scenes.owner(this.yard),pushes:crate.state.pushes,
                original,transfer,pin:scenes.pinRegion('yard','test',true)}));
        }
        if (this.tick === 11) {
            const release = [scenes.pinRegion('yard','test',false),scenes.releaseRegion(this.token),
                scenes.releaseRegion(this.token),scenes.regionStatus(this.token),scenes.unloadRegion('yard')];
            console.log('SERVICE '+JSON.stringify({release}));
        }
        if (this.tick === 17) {
            console.log('SERVICE '+JSON.stringify({gone:!this.yard.valid,absent:saves.resolve(this.key)===null,
                unloaded:scenes.regions.find(r=>r.id==='yard').state}));
            this.token = scenes.requestRegion('yard');
        }
        if (this.tick === 23) {
            const next = saves.resolve(this.key);
            console.log('SERVICE '+JSON.stringify({active:scenes.regionStatus(this.token).state,
                valid:next?.valid,pushes:crates.get(next.id)?.state.pushes,owner:scenes.owner(next)}));
        }
    }
}
