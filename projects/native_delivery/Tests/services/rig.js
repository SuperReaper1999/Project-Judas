import Original, {properties} from './subject.js';
import IK from './example.js';
import {world,console} from 'judas';
export {properties};

// Exercise the published IK example unchanged, against this project's rig.
export default class extends Original {
    start() {
        super.start();
        this.probe = new IK({entity:this.actor});
    }
    fixedUpdate(dt) {
        super.fixedUpdate(dt);
        const tick = this.tick = (this.tick || 0) + 1;
        const a = this.actor.animation;
        if (tick === 3) {
            const hand = a.jointTransform('PalmA','world');
            const socket = world.entity('100');
            const keys = this.actor.modelParts;
            const changes = [this.actor.setPartVisible(keys[0].identity,false),
                !this.actor.modelParts[0].visible,this.actor.setPartVisible(keys[0].identity,true),
                socket.setSocket(this.actor,'PalmA')];
            const limb = a.limb('reach',{root:'ShoulderA',middle:'ElbowA',end:'PalmA',
                target:hand.position,pole:{x:-1,y:0,z:1},enabled:true,weight:.5});
            const layer = a.layer('arm',{clip:'Idle',weight:.25,mask:['ShoulderA']});
            console.log('SERVICE '+JSON.stringify({changes,limb,layer,parts:keys.length,
                hand:hand.position,layers:a.layers.map(s=>s.id)}));
        }
        if (tick === 6) {
            console.log('SERVICE '+JSON.stringify({removed:[a.removeLayer('arm'),a.removeLimb('reach'),
                world.entity('100').clearSocket()]}));
        }
        if (tick < 8) return;
        this.probe.fixedUpdate();
        if ([13,23,30].includes(tick)) {
            const status = a.ikStatus, state = this.probe.state;
            console.log('SERVICE '+JSON.stringify({tick,ready:status.ready,enabled:status.enabled,
                diagnostic:status.diagnostic,configured:state.configured,changed:state.changed,
                cleared:state.cleared,targets:status.targets.map(t=>[t.id,t.status,t.positionError])}));
        }
    }
}
