import Original from './subject.js';
import {console,world} from 'judas';

export default class extends Original {
    start() {
        super.start();
        this.anchor = world.toAbsolute(this.owner.transform.position);
        const errors = [];
        try { this.planet.planetSample(this.planet.planetState.center); } catch(e) { errors.push(e.name); }
        try { world.requestOrigin({x:NaN,y:0,z:0}); } catch(e) { errors.push(e.name); }
        console.log('SERVICE '+JSON.stringify({errors,anchor:this.anchor,origin:world.origin,
            revision:world.originState.revision,sample:this.planet.planetSample(this.anchor)}));
    }
    onOriginShift(event) {
        const local = world.toLocal(this.anchor);
        console.log('SERVICE '+JSON.stringify({delta:event.delta,revision:event.revision,origin:event.origin,
            local,position:this.owner.transform.position,absolute:world.toAbsolute(local)}));
    }
    fixedUpdate(dt) {
        super.fixedUpdate(dt);
        this.step = (this.step || 0) + 1;
        if (this.step === 60) {
            const state = this.planet.planetState;
            const point = world.toAbsolute(this.entity.transform.position);
            const cleared = this.planet.clearPlanetCollision();
            const after = this.planet.planetState;
            const reacquired = this.planet.preparePlanetCollision(point);
            console.log('SERVICE '+JSON.stringify({ready:state.collisionReady,error:state.error,
                cleared,after:after.collisionReady,reacquired,
                revision:world.originState.revision,origin:world.origin,
                sample:this.planet.planetSample(this.anchor)}));
        } else if (this.step === 76) {
            const state = this.planet.planetState;
            console.log('SERVICE '+JSON.stringify({renewed:state.collisionReady,colliders:state.colliders}));
        }
    }
}
