import Studio,{properties} from './subject.js';
import {console} from 'judas';
export {properties};

export default class extends Studio {
    fixedUpdate() {
        const tick = this.tick = (this.tick||0)+1;
        const r = this.actor.ragdoll;
        if (tick === 3) {
            const errors = [];
            try { r.configureBalance({chains:[]}); } catch(e) { errors.push(e.name); }
            const before = r.balanceDiagnostics;
            r.balanceDiagnostics = true;
            try { r.requestBalance('stand'); } catch(e) { errors.push(e.name); }
            const request = r.requestBalance('stand',{motorHandoff:true,stepping:false});
            console.log('SERVICE '+JSON.stringify({errors,before,request,debug:r.balanceDiagnostics,
                pending:r.balanceState.pending}));
        } else if (tick === 7) {
            const s = r.balanceState;
            console.log('SERVICE '+JSON.stringify({active:r.active,task:s.task,status:s.status,
                pending:s.pending,diagnostic:s.diagnostic,mass:s.mass}));
        } else if (tick === 12) {
            const cancelled = r.cancelBalance();
            r.balanceDiagnostics = false;
            console.log('SERVICE '+JSON.stringify({cancelled,debug:r.balanceDiagnostics,
                status:r.balanceState.status,active:r.active,cleared:r.configureBalance(null)}));
        }
    }
}
