import {UtilityAgent,entity,input,scenes,world,ui,saves} from 'judas';
import definition from './community.ai.js';
import {walk} from './walk.js';
import {createMemory,restoreMemory,advanceMemory,deliver,trustFor} from './memory.js';
import {createPlan,restorePlan,advancePlan,completeStep,abandon} from './goals.js';
import {routine,restoreRoutine,onShift,advance,option,choices,serve} from './routine.js';

const mara='301', eli='302', shop='101', counter='102', slot='village';
const meal='meal-01';
const goals=[{id:meal,recipient:eli,steps:2,due:300,priority:.75}];
const live=id=>!!entity(id)?.valid;
const stop=id=>entity(id).setKinematicVelocity({x:0,y:0,z:0},{x:0,y:0,z:0});
const names={'101':'canteen','102':'stall','103':'bed','104':'garden','105':'tree','201':'lodge','202':'cafe'};

export default class {
    constructor() {
        this.state={plan:null,book:null,parcel:shop,closed:false,people:[],agents:[]};
        this.request=null;
    }
    start() {
        const s=this.state;
        s.plan=createPlan(mara,goals);
        s.book=createMemory(eli,2,36000);
        s.people=[routine(mara,420,60),routine(eli,240,100)];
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
            typeof s.closed!=='boolean' || !Array.isArray(s.people) || s.people.length!==2 ||
            !Array.isArray(s.agents) || s.agents.length!==2 ||
            s.book.sequence!==(kind?1:0) || s.book.records.length!==(kind && s.plan.tick-g.ended<36000?1:0) ||
            (r && (r.target!==mara || r.kind!==kind || r.tick!==g.ended ||
                   r.trust!==(kind==='kept' ? .6 : -.4)))) throw Error('Invalid village receipt or roster');
        s.people=[restoreRoutine(s.people[0],mara,s.plan.tick),restoreRoutine(s.people[1],eli,s.plan.tick)];
        this.setup(true);
        console.log('VILLAGE_RESTORED');
    }
    setup(restoring) {
        const s=this.state;
        this.agents=s.people.map((r,i)=>{
            const halt=()=>stop(r.owner);
            const job={update:(dt,_,choice)=>this.act(r,dt,choice),stop:halt};
            const agent=new UtilityAgent(definition,{
                work:job,eat:job,sleep:job,deliver:job,wait:{update:halt}
            },i===0?'Mara':'Eli');
            if (restoring) agent.restore(s.agents[i]);
            s.agents[i]=agent.snapshot();
            return agent;
        });
    }
    options(r) {
        const s=this.state,g=s.plan.goals[0];
        const stations=r.owner===mara?{food:shop,bed:'103',job:'104'}:
            {food:'202',bed:'201',job:counter};
        const list=choices(r,s.plan.tick,stations,id=>live(id) && !(s.closed && id==='104'));
        if (r.owner===mara && g.status==='active') list.push(option('deliver',meal,g.priority));
        if (r.owner===eli && onShift(s.plan.tick) && live('105'))
            list.push(option('work','105',.35-.4*trustFor(s.book,mara)));
        return list;
    }
    act(r,dt,choice) {
        const s=this.state;
        // Utility decisions are less frequent than physics. Never credit a stale action.
        if (!this.options(r).some(c=>c.action===choice.action && c.target===choice.target)) {
            stop(r.owner);
            return;
        }
        const actor=entity(r.owner);
        if (choice.action!=='deliver') {
            if (walk(actor,entity(choice.target),dt,4)) serve(r,choice.action,s.plan.tick);
            return;
        }
        if (s.parcel===shop) {
            if (walk(actor,entity(shop),dt,4) && completeStep(s.plan,meal,0)) s.parcel=mara;
            return;
        }
        const a=actor.transform.position,b=entity(eli).transform.position,c=entity(counter).transform.position;
        if (Math.hypot(a.x-b.x,a.y-b.y)<=1 && Math.hypot(b.x-c.x,b.y-c.y)<.12) {
            stop(mara);
            if (completeStep(s.plan,meal,1)) s.parcel=eli;
        } else walk(actor,entity(counter),dt,4);
    }
    fixedUpdate(dt) {
        const s=this.state,g=s.plan.goals[0],tick=s.plan.tick+1;
        const pending=g.status==='active';
        advancePlan(s.plan,tick);
        advanceMemory(s.book,tick);
        if (!live(counter) || (!g.progress && !live(shop))) abandon(s.plan,meal);
        for (let i=0;i<2;i++) {
            const r=s.people[i];
            advance(r,tick);
            this.agents[i].tick(dt,()=>this.options(r),this);
            s.agents[i]=this.agents[i].snapshot();
        }
        if (pending && g.status!=='active') {
            if (g.status==='fulfilled' && s.parcel===eli) deliver(s.book,1,mara,'kept',.6);
            if (g.status==='expired' && s.parcel!==eli) deliver(s.book,1,mara,'missed',-.4);
            console.log('OUTCOME '+g.status);
        }
        if (tick%15===0) console.log('VILLAGE '+JSON.stringify({
            tick,people:s.people,goal:g,book:s.book,parcel:s.parcel,closed:s.closed,
            positions:s.people.map(r=>entity(r.owner).transform.position),
            actions:this.agents.map(a=>a.inspection.selected?.action),
            targets:this.agents.map(a=>a.inspection.selected?.target)
        }));
    }
    uiUpdate() {
        const s=this.state, tick=s.plan.tick;
        if (input.pressed('raise_fatigue')) s.people[0].fatigue=1000;
        if (input.pressed('raise_hunger')) s.people[0].hunger=1000;
        if (input.pressed('hurt_guard')) s.closed=!s.closed;
        if (!saves.busy) {
            if (input.pressed('restart')) {scenes.reload();return;}
            if (input.pressed('save_game')) this.request=saves.save(slot);
            else if (input.pressed('load_game')) this.request=saves.load(slot);
        }
        const hud=ui.get('ai_workshop');
        if (!hud) return;
        const g=s.plan.goals[0];
        hud.get('title').text='VILLAGE   |   Day '+(1+Math.floor(Math.max(0,tick-1)/1200))+
            (onShift(tick)?'   Work shift':'   Night')+'   |   Garden '+(s.closed?'closed':'open')+
            '   |   Meal '+(g.status==='active'?(g.progress?'in transit':'promised')+' '+((g.due-tick)/60).toFixed(1)+'s':g.status)+
            '\nH hunger   T fatigue   D toggle garden   K save   L load   R restart';
        hud.get('status').text=s.people.map((r,i)=>{
            const choice=this.agents[i].inspection.selected;
            return (i===0?'Mara':'Eli')+'   '+(choice?.action??'wait')+' '+(names[choice?.target]??'')+
                '   |   hunger '+Math.round(r.hunger/10)+'%   tired '+Math.round(r.fatigue/10)+
                '%   |   work '+(r.worked/60).toFixed(1)+'s';
        }).join('\n')+'\nEli trust in Mara '+trustFor(s.book,mara).toFixed(2)+'   '+
            (this.request?saves.status(this.request)?.state??'':'');
    }
    presentationUpdate() {
        world.setView({position:{x:0,y:0,z:25},rotation:{w:1,x:0,y:0,z:0}},60,
            {projection:'orthographic',height:17,near:.01,far:100});
    }
    destroy() {
        this.agents?.forEach(a=>a.dispose());
        world.clearView();
    }
}
