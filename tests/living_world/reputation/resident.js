import Conversation from './conversation.js';
import {entity,input,saves,ui} from 'judas';
import {trustFor} from './memory.js';
import {visibleOutcome,settle,checkReceipt} from './reputation.js';

const stand='101',shutter='601',slot='reputation',radius=1.35;
const names={'301':'Mara','302':'Eli','303':'Jo','304':'Ada'};
const listener=id=>id==='302'||id==='304';
const live=id=>!!entity(id)?.valid;

export default class extends Conversation {
    constructor(context) {
        super(context);
        this.state.receipt=null;
        this.state.opened=false;
    }
    restore() {
        super.restore();
        checkReceipt(this.state);
        if (typeof this.state.opened!=='boolean') throw Error('Invalid market setting');
    }
    onSignal(event) {
        if (this.state.receipt?.sequence!==this.state.drive) super.onSignal(event);
    }
    score() {
        const s=this.state;
        if (!live(stand)) return 0;
        if (s.receipt?.sequence===s.drive) return s.receipt.result;
        return super.score();
    }
    beginMarket() {
        const s=this.state;
        s.drive++;
        s.sent=null;
        s.when=s.book.tick+2;
    }
    fixedUpdate(dt) {
        const s=this.state;
        if (s.book.tick===339 && s.drive===3) this.beginMarket();
        super.fixedUpdate(dt);
        if (!listener(this.id)) return;
        const tick=s.book.tick;
        if (tick%6===0 && live(stand) && s.accounts.sequence===s.drive &&
            s.receipt?.sequence!==s.drive && tick-s.when<1800) {
            // A missing prop alone is not evidence of an open market.
            const closed=live(shutter);
            const markers=new Map();
            if (closed && !s.opened) markers.set(shutter,-1);
            if (!closed && s.opened) markers.set(stand,1);
            const result=visibleOutcome(this.sense(radius),markers,radius);
            const event={sequence:s.drive,tick:s.when,target:stand,kind:'market'};
            if (settle(s,event,result,1800,.8))
                console.log('VERIFIED '+JSON.stringify({owner:this.id,receipt:s.receipt}));
        }
        if (tick%15===0) console.log('REPUTATION '+JSON.stringify({
            owner:this.id,tick,receipt:s.receipt,records:s.book.records,sequence:s.book.sequence
        }));
    }
    uiUpdate() {
        const s=this.state;
        const open=input.pressed('restock');
        if (open) s.opened=true;
        if (open || input.pressed('raise_fatigue')) this.beginMarket();
        const hud=ui.get('ai_workshop');
        if (this.id==='301') {
            if (open && live(shutter)) entity(shutter).destroy();
            if (input.pressed('hurt_guard') && live(stand)) entity(stand).destroy();
            if (!saves.busy) {
                if (input.pressed('save_game')) this.request=saves.save(slot);
                else if (input.pressed('load_game')) this.request=saves.load(slot);
            }
            if (hud) hud.get('title').text='MARKET '+(s.drive-2)+'   |   Mara says open. Jo says closed.   Red shutter = closed.\n'+
                'T repeat   F open and repeat   D remove stall   K save   L load   '+
                (this.request?saves.status(this.request)?.state??'':'');
        }
        if (!hud) return;
        const note=listener(this.id)?
            'Mara '+trustFor(s.book,'301').toFixed(2)+'   Jo '+trustFor(s.book,'303').toFixed(2)+
            '   |   '+(s.receipt?.sequence===s.drive?(s.receipt.result===1?'saw open':'saw closed'):
            (s.accounts.sequence===s.drive?s.accounts.reports.length+' reports':'no reports')):
            (s.sent?'told '+names[s.sent]:'waiting');
        hud.get('npc'+this.id).text=names[this.id]+'   |   '+note+'   |   '+
            (this.agent.inspection.selected?.action??'choosing');
    }
}
