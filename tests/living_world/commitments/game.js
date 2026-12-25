import {UtilityAgent,entity,input,scenes,world,ui,saves} from 'judas';
import definition from './community.ai.js';
import {walk} from './walk.js';
import {createMemory,restoreMemory,advanceMemory,deliver,trustFor} from './memory.js';
import {createPlan,restorePlan,advancePlan,completeStep,abandon,candidates} from './goals.js';

const mara='301', eli='302', shop='101', counter='102', slot='promises';
const promise='meal-01', breakId='rest-01';
const goals=[
    {id:promise,recipient:eli,steps:2,due:360,priority:.75},
    {id:breakId,recipient:null,steps:45,due:900,priority:.3}
];
const live=id=>!!entity(id)?.valid;
const zero={x:0,y:0,z:0};
const option=(action,target,score)=>({action,target,facts:{score}});

export default class {
    constructor() {
        this.state={plan:null,book:null,parcel:shop,urgent:false,hold:false,
                    courier:null,customer:null};
        this.request=null;
    }
    start() {
        this.state.plan=createPlan(mara,goals);
        this.state.book=createMemory(eli,2,36000);
        this.setup(false);
    }
    restore() {
        const s=this.state;
        s.plan=restorePlan(s.plan,mara,goals);
        s.book=restoreMemory(s.book,eli,2,36000);
        const g=s.plan.goals[0];
        const kind=g.status==='fulfilled'?'kept':g.status==='expired'?'missed':null;
        const r=s.book.records[0];
        if (s.book.tick!==s.plan.tick || s.parcel!==[shop,mara,eli][g.progress] ||
            typeof s.urgent!=='boolean' || typeof s.hold!=='boolean' ||
            s.book.sequence!==(kind?1:0) || s.book.records.length!==(kind && s.plan.tick-g.ended<36000?1:0) ||
            (r && (r.target!==mara || r.kind!==kind || r.tick!==g.ended ||
                   r.trust!==(kind==='kept' ? .6 : -.4)))) throw Error('Inconsistent parcel or receipt');
        this.setup(true);
        console.log('PROMISE_RESTORED');
    }
    setup(restoring) {
        const s=this.state;
        const stop=()=>entity(mara).setKinematicVelocity(zero,zero);
        this.stop=stop;
        this.courier=new UtilityAgent(definition,{
            pursue:{update:(dt,_,choice)=>this.act(dt,choice.target),stop},
            wait:{update:stop}
        },'Mara');
        this.customer=new UtilityAgent(definition,{
            thank:{start:()=>entity(eli).setSprite({flipX:true})},
            decline:{start:()=>entity(eli).setSprite({flipX:false})},
            wait:{}
        },'Eli');
        for (const key of ['courier','customer']) {
            if (restoring) this[key].restore(s[key]);
            s[key]=this[key].snapshot();
        }
    }
    act(dt,id) {
        const s=this.state;
        const g=s.plan.goals.find(row=>row.id===id);
        if (s.hold || g?.status!=='active') {this.stop();return;}
        if (id===breakId) {
            this.stop();
            completeStep(s.plan,id,g.progress);
            return;
        }
        const actor=entity(mara);
        const pickup=g.progress===0;
        if (!walk(actor,entity(pickup?shop:counter),dt)) return;
        if (pickup) {
            if (s.parcel===shop && completeStep(s.plan,promise,0)) s.parcel=mara;
            return;
        }
        const a=actor.transform.position,b=entity(eli).transform.position;
        if (Math.hypot(a.x-b.x,a.y-b.y)<=1 && s.parcel===mara &&
            completeStep(s.plan,promise,1)) s.parcel=eli;
    }
    fixedUpdate(dt) {
        const s=this.state, plan=s.plan, g=plan.goals[0];
        const pending=g.status==='active';
        advancePlan(plan,plan.tick+1);
        advanceMemory(s.book,plan.tick);
        if (!live(counter) || !live(eli) || (!g.progress && !live(shop))) abandon(plan,promise);
        this.courier.tick(dt,()=>[
            ...candidates(plan,row=>s.hold?0:row.id===breakId&&s.urgent?1:row.priority),
            option('wait',mara,.1)
        ],this);
        // Eli knows the agreed deadline and his own inventory. Loss of the
        // counter cancels the agreement without telling him who was at fault.
        if (pending && g.status!=='active') {
            if (g.status==='fulfilled' && s.parcel===eli) deliver(s.book,1,mara,'kept',.6);
            if (g.status==='expired' && s.parcel!==eli) deliver(s.book,1,mara,'missed',-.4);
            console.log('OUTCOME '+g.status);
        }
        this.customer.tick(dt,()=>{
            const trust=trustFor(s.book,mara);
            return [option('thank',mara,Math.max(0,trust)),option('decline',mara,Math.max(0,-trust)),
                    option('wait',eli,.1)];
        },this);
        s.courier=this.courier.snapshot();
        s.customer=this.customer.snapshot();
        if (plan.tick%15===0) console.log('PROMISE '+JSON.stringify({
            plan,book:s.book,parcel:s.parcel,position:entity(mara).transform.position,
            choice:this.courier.inspection.selected?.target,reaction:this.customer.inspection.selected?.action
        }));
    }
    uiUpdate() {
        const s=this.state;
        if (input.pressed('raise_fatigue')) s.urgent=true;
        if (input.pressed('raise_hunger')) s.hold=!s.hold;
        if (input.pressed('hurt_guard') && live(counter)) entity(counter).destroy();
        if (!saves.busy) {
            if (input.pressed('restart')) {scenes.reload();return;}
            if (input.pressed('save_game')) this.request=saves.save(slot);
            else if (input.pressed('load_game')) this.request=saves.load(slot);
        }
        const hud=ui.get('ai_workshop');
        if (!hud) return;
        const [g,rest]=s.plan.goals;
        const courier=s.hold?'on hold':this.courier.inspection.selected?.target===breakId?'resting':
            g.status==='active'?(g.progress?'carrying lunch':'collecting lunch'):'waiting';
        hud.get('title').text='LUNCH RUN   |   Mara promised Eli a meal within six seconds.\n'+
            'T urgent rest   H hold / resume   D remove counter   K save   L load   R restart';
        hud.get('status').text='Mara   |   '+courier+'   |   rest '+rest.progress+'/45   |   '+g.status+
            '   |   '+Math.max(0,(g.due-s.plan.tick)/60).toFixed(1)+' s left\n'+
            'Eli   |   '+(s.parcel===eli?'meal received':'no meal')+'   |   trust '+trustFor(s.book,mara).toFixed(2)+
            '   |   '+(this.customer.inspection.selected?.action??'waiting')+'\n'+
            (this.request?saves.status(this.request)?.state??'':'');
    }
    presentationUpdate() {
        world.setView({position:{x:0,y:0,z:25},rotation:{w:1,x:0,y:0,z:0}},60,
            {projection:'orthographic',height:17,near:.01,far:100});
    }
    destroy() {
        this.courier?.dispose();
        this.customer?.dispose();
        world.clearView();
    }
}
