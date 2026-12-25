import {UtilityAgent,AITargetReservations,entity,input,scenes,world,ui,saves} from 'judas';
import definition from './community.ai.js';
import {walk} from './walk.js';
import {createMemory,restoreMemory,advanceMemory,deliver,trustFor} from './memory.js';
import {routine,restoreRoutine,onShift,advance,option,choices,serve} from './routine.js';
import {offer,restoreJob,pending,maintain,reply,contribute} from './cooperation.js';

const mara='301', eli='302', east='104', west='106', slot='garden';
const id='spring-01', lease='garden:bed', cost=90, deadline=660;
const sites=[{job:east,food:'101',bed:'201'},{job:'102',food:'202',bed:'103'}];
const live=key=>!!entity(key)?.valid;
const stop=who=>entity(who).setKinematicVelocity({x:0,y:0,z:0},{x:0,y:0,z:0});
const terms=start=>offer(id,mara,eli,start,deadline,cost);
const near=(who,site)=>{
    if (!live(who) || !live(site)) return false;
    const a=entity(who).transform.position,b=entity(site).transform.position;
    return Math.hypot(a.x-b.x,a.y-b.y)<.12;
};

export default class {
    constructor() {
        this.state={tick:0,people:[],agents:[],history:null,thanks:null,job:null,closed:false,seed:eli};
        this.request=null;
    }
    start() {
        const s=this.state;
        s.people=[routine(mara,50,50),routine(eli,100,80)];
        s.history=createMemory(eli,2,36000);
        s.thanks=createMemory(mara,2,36000);
        deliver(s.history,1,mara,'kept',.6);
        this.setup(false);
    }
    restore() {
        const s=this.state;
        if (!Array.isArray(s.people) || s.people.length!==2 || !Array.isArray(s.agents) ||
            s.agents.length!==2 || typeof s.closed!=='boolean') throw Error('Invalid garden roster');
        s.people=[restoreRoutine(s.people[0],mara,s.tick),restoreRoutine(s.people[1],eli,s.tick)];
        s.history=restoreMemory(s.history,eli,2,36000);
        s.thanks=restoreMemory(s.thanks,mara,2,36000);
        if (s.job!==null) {
            s.job=restoreJob(s.job,terms(s.job.start),s.tick);
            if (s.job.start<60 || s.people[0].worked<60)
                throw Error('Invalid garden preparation');
        }
        const done=s.job?.status==='done', r=s.thanks.records[0], prior=s.history.records[0];
        if (s.history.tick!==s.tick || s.thanks.tick!==s.tick || s.history.sequence!==1 ||
            s.history.records.length!==(s.tick<36000?1:0) ||
            (prior && (prior.target!==mara || prior.tick!==0 ||
                !((prior.kind==='kept' && prior.trust===.6) || (prior.kind==='missed' && prior.trust===-.4)))) ||
            s.seed!==(done?east:eli) || s.thanks.sequence!==(done?1:0) ||
            s.thanks.records.length!==(done && s.tick-s.job.ended<36000?1:0) ||
            (r && (r.target!==eli || r.kind!=='helped' || r.trust!==.5 || r.tick!==s.job.ended)))
            throw Error('Inconsistent garden receipt');
        this.setup(true);
        if (done) this.showCrop();
        console.log('GARDEN_RESTORED');
    }
    showCrop() {
        for (const site of [east,west]) {
            if (live(site)) entity(site).setSprite({tint:{x:.35,y:1,z:.25,w:1}});
        }
    }
    setup(restoring) {
        const s=this.state;
        this.claim=new AITargetReservations();
        this.ready=[false,false];
        this.agents=s.people.map((r,i)=>{
            const halt=()=>stop(r.owner);
            const update=(dt,_,choice)=>this.act(i,dt,choice);
            const job={update,stop:halt};
            const agent=new UtilityAgent(definition,{
                work:job,eat:job,sleep:job,decline:job,wait:{update:halt},
                plant:{update,stop:()=>{halt();this.claim.release(lease);}}
            },i===0?'Mara':'Eli');
            if (restoring) agent.restore(s.agents[i]);
            s.agents[i]=agent.snapshot();
            return agent;
        });
    }
    options(i) {
        const s=this.state,r=s.people[i],j=s.job;
        const list=choices(r,s.tick,sites[i],key=>live(key) && !(s.closed && key===east));
        if (!pending(j) || s.closed || !this.claim.available(lease)) return list;
        if (r.owner===j.from) list.push(option('plant',id,.8));
        if (r.owner===j.to) {
            if (j.status==='offered') {
                const help=.4+.5*trustFor(s.history,j.from);
                list.push(option('plant',id,help),option('decline',id,r.sleeping?1:.5));
            } else list.push(option('plant',id,.75));
        }
        return list;
    }
    act(i,dt,choice) {
        const s=this.state,r=s.people[i],who=r.owner,j=s.job;
        if (!this.options(i).some(c=>c.action===choice.action && c.target===choice.target)) {
            stop(who);
            return;
        }
        if (choice.action==='decline') {
            stop(who);
            reply(j,choice.target,who,false,s.tick);
            return;
        }
        if (choice.action==='plant') {
            if (who===eli && j.status==='offered') reply(j,choice.target,who,true,s.tick);
            const site=i===0?east:west;
            this.ready[i]=walk(entity(who),entity(site),dt,4);
            return;
        }
        if (!walk(entity(who),entity(choice.target),dt,4)) return;
        serve(r,choice.action,s.tick);
        // Address the offer once, after a second of actual garden preparation.
        if (who===mara && choice.action==='work' && r.worked>=60 && !j &&
            s.tick<=deadline-cost && live(west)) s.job=terms(s.tick);
    }
    fixedUpdate(dt) {
        const s=this.state,t=++s.tick;
        advanceMemory(s.history,t);
        advanceMemory(s.thanks,t);
        maintain(s.job,t,!s.closed && live(east) && live(west));
        this.ready=[false,false];
        for (let i=0;i<2;i++) {
            advance(s.people[i],t);
            this.agents[i].tick(dt,()=>this.options(i),this);
            s.agents[i]=this.agents[i].snapshot();
        }
        const j=s.job;
        // Commit only after both callbacks for this tick. Leases are transient.
        if (j?.status==='accepted' && this.ready[0] && this.ready[1] &&
            near(mara,east) && near(eli,west) && s.seed===eli && this.claim.acquire(lease,.25)) {
            if (contribute(j,id,mara,eli,t)) {
                s.seed=east;
                deliver(s.thanks,1,eli,'helped',.5);
                this.claim.release(lease);
                this.showCrop();
                console.log('GARDEN_PLANTED');
            }
        } else this.claim.release(lease);
        if (t%15===0) console.log('GARDEN '+JSON.stringify({
            tick:t,people:s.people,job:j,seed:s.seed,closed:s.closed,thanks:s.thanks,history:s.history,
            positions:s.people.map(r=>entity(r.owner).transform.position),
            actions:this.agents.map(a=>a.inspection.selected?.action)
        }));
    }
    uiUpdate() {
        const s=this.state;
        if (input.pressed('raise_fatigue')) s.people[1].fatigue=1000;
        if (input.pressed('hurt_guard')) s.closed=!s.closed;
        if (input.pressed('raise_social') && !s.job) {
            // Fixture control: swap the starting history before the offer.
            s.history=createMemory(eli,2,36000);
            deliver(s.history,1,mara,'missed',-.4);
            advanceMemory(s.history,s.tick);
        }
        if (!saves.busy) {
            if (input.pressed('restart')) {scenes.reload();return;}
            if (input.pressed('save_game')) this.request=saves.save(slot);
            else if (input.pressed('load_game')) this.request=saves.load(slot);
        }
        const hud=ui.get('ai_workshop');
        if (!hud) return;
        const j=s.job;
        hud.get('title').text='GARDEN PARTNERS   |   '+(s.closed?'Closed':'Open')+'   |   Mara asks Eli to plant together'+
            '\nC prior letdown (before request)   T tire Eli   D toggle garden   K save   L load   R restart';
        hud.get('status').text=s.people.map((r,i)=>(i===0?'Mara':'Eli')+' '+(this.agents[i].inspection.selected?.action??'wait')+
            '   tired '+Math.round(r.fatigue/10)+'%').join('   |   ')+'\n'+
            (j?j.status+'   '+j.progress+'/'+cost:'Preparing bed')+'   |   Seed '+(s.seed===eli?'with Eli':'planted')+
            '   |   Trust in Mara '+trustFor(s.history,mara).toFixed(2)+'   |   Thanks '+s.thanks.sequence+
            '\n'+(this.request?saves.status(this.request)?.state??'':'');
    }
    presentationUpdate() {
        world.setView({position:{x:0,y:0,z:25},rotation:{w:1,x:0,y:0,z:0}},60,
            {projection:'orthographic',height:17,near:.01,far:100});
    }
    destroy() {
        this.agents?.forEach(a=>a.dispose());
        this.claim?.dispose();
        world.clearView();
    }
}
