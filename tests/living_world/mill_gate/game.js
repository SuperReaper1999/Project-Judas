import {entity,input,physics,ui} from 'judas';
import MillSurvey from './mill.js';
import {count} from './schedule.js';

// The north pair in the eastern hamlet shares a clock. The south pair has its own lane.
const lane=2;
export default class FieldGate extends MillSurvey {
    bind(loading) {
        super.bind(loading);
        this.gate=entity('8000');
        const row=this.state.rows[lane];
        if(!loading) {
            row.requiresDetail=false;
            this.state.gateRequested=false;
        }
        if(typeof row.requiresDetail!=='boolean'||typeof this.state.gateRequested!=='boolean'||
            (row.requiresDetail&&!row.near)) throw Error('Invalid field gate save');
        this.setGate(row.requiresDetail);
        this.notice='';
    }
    setGate(closed) {
        if(!this.gate.setColliderEnabled(closed)) throw Error('Missing field gate collider');
        this.gate.renderVisible=closed;
    }
    clearToClose(row) {
        const center=this.gate.transform.position;
        // The native query sees live bodies. Parked capsules only have logical poses.
        // Allow one queued .1 m motor displacement, the .26 m radius and .02 m skin.
        const poses=row.near?this.people[lane].map(p=>p.body.transform.position):row.poses;
        if(poses.some(p=>Math.abs(p.x-center.x)<=1.2+.38 && Math.abs(p.z-center.z)<=.15+.38)) return false;
        const area=physics.overlapShape({kind:'box',halfExtents:{x:1.3,y:1.1,z:.25}},
            {position:center},1,{ignored:[this.gate]});
        return !area.truncated && area.hits.length===0;
    }
    fixedUpdate() {
        super.fixedUpdate();
        // Both policies publish the gate change on the east district's ordinary slot.
        // Its old-geometry clock is current and the next action follows a physics step.
        if(!this.state.gateRequested||(this.state.tick-1)%count!==lane)return;
        this.state.gateRequested=false;
        const row=this.state.rows[lane], closing=!row.requiresDetail;
        if(closing) {
            if(row.town.vale.tick!==this.state.tick)throw Error('Gate needs a current lane');
            if(!this.clearToClose(row)) {
                this.notice=' (occupied)';
                return;
            }
            if(!row.near)this.change(lane,row,true);
        }
        this.setGate(closing);
        row.requiresDetail=closing;
        this.notice='';
    }
    report() {
        super.report();
        const p=this.gate.transform.position;
        // Probe the panel clear of the worker path so the test observes the collider.
        const hit=physics.raycast({x:p.x+.9,y:p.y,z:p.z+2},{x:0,y:0,z:-1},4);
        console.log('FIELD_GATE '+JSON.stringify({tick:this.state.tick,closed:this.state.rows[lane].requiresDetail,
            collider:hit?.entityId??null,notice:this.notice}));
    }
    uiUpdate() {
        if(input.pressed('field_gate'))this.state.gateRequested=!this.state.gateRequested;
        super.uiUpdate();
        const hud=ui.get('ai_workshop');
        if(hud) {
            const position=this.state.rows[lane].requiresDetail?'closed':'open';
            const feedback=this.state.gateRequested?' (requested)':this.notice;
            hud.get('status').text+='   |   D east gate '+position+feedback;
        }
    }
}
