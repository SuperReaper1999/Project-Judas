import Original from './example.js';
import {console} from 'judas';

// Run the documented entry, impulse and return first. Then test physical
// mode changes and error recovery on a rig without a balance controller.
export default class extends Original {
    fixedUpdate() {
        super.fixedUpdate();
        const r = this.entity.ragdoll;
        if (this.steps === 2) {
            this.tip = r.body('Root/Elbow/Tip');
            console.log('SERVICE '+JSON.stringify({entered:this.state.entered,active:r.active,
                tip:this.tip?.valid,velocity:this.tip?.velocity}));
        } else if (this.steps === 37) {
            const errors = [];
            for (const fn of [()=>r.requestBalance('stand'),()=>r.balanceDiagnostics,()=>r.setMode('unknown')]) {
                try { fn(); errors.push('accepted'); } catch (e) { errors.push(e.name); }
            }
            const balance = [r.configureBalance(null),r.cancelBalance(),r.balanceState.status];
            r.enabled = true;
            r.receiveContactEvents = true;
            const configured = r.configurePhysical({enabled:true,regions:[{id:'arm',joints:['Root/Elbow','Root/Elbow/Tip'],
                enabled:true,stiffness:30,damping:4,maxTorque:20,effortWeight:1,poseWeight:1}]});
            console.log('SERVICE '+JSON.stringify({left:this.state.left,active:r.active,stale:!this.tip.valid,
                events:r.receiveContactEvents,errors,balance,configured,request:r.setMode('partial',{fade:.1})}));
        } else if (this.steps === 49) {
            const s = r.physicalState;
            console.log('SERVICE '+JSON.stringify({mode:s.mode,diagnostic:s.diagnostic,
                handoff:r.setMode('passive',{fade:.1})}));
        } else if (this.steps === 61) {
            console.log('SERVICE '+JSON.stringify({mode:r.physicalState.mode,active:r.active}));
        }
    }
}
