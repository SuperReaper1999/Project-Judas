import {AISenses,UtilityAgent,entity,input,signals,world,ui,saves} from 'judas';
import definition from './community.ai.js';
import {walk} from './walk.js';
import {createMemory,advanceMemory,trustFor,deliver} from './memory.js';
import {restoreWitnessMemory,witnessEvent,reportFor,hearReport} from './evidence.js';

const stand='101', channel='haven.report', slot='witness';
const names={'301':'Mara','302':'Eli','303':'Jo'};
const capacity=2, lifetime=3600, range=6;
const zero={x:0,y:0,z:0};

export default class {
    constructor({entity}) {
        this.actor=entity;
        this.state={book:null,brain:null};
        this.request=null;
    }
    start() {
        this.state.book=createMemory(String(this.actor.id),capacity,lifetime);
        this.setup(false);
    }
    restore() {
        this.state.book=restoreWitnessMemory(this.state.book,String(this.actor.id),capacity,lifetime);
        this.setup(true);
        console.log('RESTORED '+this.state.book.owner);
    }
    setup(restoring) {
        const stop=()=>this.actor.setKinematicVelocity(zero,zero);
        const approach=id=>({update:dt=>{
            const goal=entity(id);
            if (goal?.valid && entity(stand)?.valid) walk(this.actor,goal,dt);
            else stop();
        },stop});
        this.agent=new UtilityAgent(definition,{
            assist:approach(stand), investigate:approach('204'), wait:{update:stop}
        },names[this.state.book.owner]);
        if (restoring) this.agent.restore(this.state.brain);
        this.state.brain=this.agent.snapshot();
        this.sensor=new AISenses({interval:0,maxRaycasts:8,maxResults:8,maxCandidates:16});
        signals.subscribe(channel);
    }
    tell(id) {
        const report=reportFor(this.state.book,stand);
        const recipient=entity(id);
        if (report && recipient?.valid && entity(stand)?.valid)
            signals.send(recipient,channel,report);
    }
    onSignal({name,senderId,payload}) {
        const book=this.state.book;
        const peer=book.owner==='302'?'301':book.owner==='301'?'302':null;
        if (name!==channel || senderId!==peer || !entity(stand)?.valid ||
            payload?.target!==stand || payload.kind!=='foodDrive') return;
        const accepted=hearReport(book,senderId,payload,.5,.8);
        console.log('RECEIPT '+book.owner+' '+accepted);
        // Deliberate return trip tests the original witness's replay guard.
        if (accepted && book.owner==='302') this.tell('301');
    }
    fixedUpdate(dt) {
        const book=this.state.book;
        advanceMemory(book,book.tick+1);
        const present=!!entity(stand)?.valid;
        if (book.tick===30 && present) {
            const sample=this.sensor.sample(this.actor.transform.position,range,
                                            {visibility:true,planar:true});
            const target=sample.targets.find(t=>t.entityId===stand);
            const seen=witnessEvent(book,{target:stand,sequence:1,tick:30,kind:'foodDrive'},
                                    sample,range,.8);
            console.log('SIGHT '+JSON.stringify({id:book.owner,seen,visible:target?.visible??null,
                distance:target?.distance??null,rays:sample.raycasts,stale:sample.stale}));
        }
        this.agent.tick(dt,()=>{
            const trust=trustFor(book,stand);
            const firsthand=reportFor(book,stand)?.witness===book.owner;
            return [
                {action:'assist',target:stand,facts:{trust},eligible:present&&firsthand,
                 reason:'Requires direct witness and a live stand'},
                {action:'investigate',target:'204',facts:{trust},
                 eligible:present&&!firsthand&&trust>0&&!!entity('204')?.valid,
                 reason:'Requires a report and a live meeting point'},
                {action:'wait',target:book.owner,facts:{available:1}}
            ];
        },this);
        this.state.brain=this.agent.snapshot();
        if (book.tick%30===0) console.log('RESIDENT '+JSON.stringify({book,present,
            choice:this.agent.inspection.selected?.action,position:this.actor.transform.position}));
    }
    uiUpdate() {
        const book=this.state.book;
        const hud=ui.get('ai_workshop');
        if (book.owner==='301') {
            if (input.pressed('raise_hunger')) this.tell('302');
            if (input.pressed('raise_fatigue') && entity('220')?.valid) entity('220').destroy();
            if (input.pressed('hurt_guard') && entity(stand)?.valid) entity(stand).destroy();
            if (!saves.busy) {
                if (input.pressed('save_game')) this.request=saves.save(slot);
                else if (input.pressed('load_game')) this.request=saves.load(slot);
            }
            if (hud) hud.get('title').text='WEST CANTEEN  /  Food drive at tick 30.   H tell Eli   K save   L load\n'+
                'C replace memories for Eli   D remove stand   T remove wall   '+
                (this.request?saves.status(this.request)?.state??'':'');
        }
        if (book.owner==='302' && input.pressed('raise_social')) {
            deliver(book,Math.max(2,book.sequence+1),'102','greeting',.1);
            deliver(book,book.sequence+1,'103','greeting',.1);
        }
        if (!hud) return;
        const report=reportFor(book,stand);
        const how=!report?'unaware':report.witness===book.owner?'witness':'heard from '+names[report.witness];
        hud.get('npc'+book.owner).text=names[book.owner]+'  |  '+how+'  |  trust '+
            trustFor(book,stand).toFixed(2)+'  |  '+(this.agent.inspection.selected?.action??'choosing');
    }
    presentationUpdate() {
        if (this.state.book.owner==='301')
            world.setView({position:{x:0,y:0,z:25},rotation:{w:1,x:0,y:0,z:0}},60,
                          {projection:'orthographic',height:17,near:.01,far:100});
    }
    destroy() {
        this.agent?.dispose();
        this.sensor?.dispose();
        if (this.state.book?.owner==='301') world.clearView();
    }
}
