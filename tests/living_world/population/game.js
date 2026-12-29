import {UtilityAgent,entity,input,scenes,world,ui,saves} from 'judas';
import definition from './community.ai.js';
import {walk} from './walk.js';
import {option} from './routine.js';
import {capacity,entitled} from './harvest.js';
import {create,restore,advance,available,current,goods,trust,hungry} from './settlement.js';
import {schedule,count,spacing,speed,travel} from './schedule.js';

const slot='survey',zero={x:0,y:0,z:0};
const key=(i,id)=>String(i*1000+id);
const actor=(i,j)=>entity(key(i,301+j));
const stop=a=>a.setKinematicVelocity(zero,zero);
const point=a=>a.transform.position;
const sites=[101,103,202,203,204];

export default class {
    constructor() {
        this.state={tick:0,x:0,east:false,dwell:0,full:false,rows:[],body:0,abstract:0,peak:0};
        this.request=null;
    }
    start() {
        for (let i=0;i<count;i++) {
            this.state.rows.push({id:key(i,301),near:true,town:create(),poses:[],agents:[],choices:[null,null]});
        }
        this.setup(false);
    }
    restore() {
        const s=this.state;
        if (!Number.isSafeInteger(s.tick) || s.tick<0 || !Number.isFinite(s.x) || s.x<0 || s.x>spacing*(count-1) ||
            !Number.isInteger(s.dwell) || s.dwell<0 || s.dwell>240 || typeof s.east!=='boolean' || typeof s.full!=='boolean' || s.rows.length!==count)
            throw Error('Invalid survey');
        for (let i=0;i<count;i++) {
            const r=s.rows[i];
            r.town=restore(r.town);
            if (r.id!==key(i,301) || typeof r.near!=='boolean' || r.choices.length!==2 ||
                r.poses.length!==(r.near?0:2) || r.poses.some(p=>!Number.isFinite(p.x) || !Number.isFinite(p.y) ||
                    Math.abs(p.x-i*spacing)>10 || Math.abs(p.y)>4 || p.z!==0)) throw Error('Invalid district');
            schedule(i,s.tick+1,s.x,r.near,s.full,r.town.vale.tick);
        }
        this.setup(true);
        console.log('SURVEY_RESTORED');
    }
    setup(loading) {
        this.targets=[];
        this.brains=this.state.rows.map((r,i)=>{
            const map={};
            for (const id of sites) map[key(i,id)]=point(entity(key(i,id)));
            this.targets.push(map);
            return [0,1].map(j=>{
                const a=actor(i,j);
                if (!r.near) a.renderVisible=false; // The save already disabled its collider.
                const update=(_,ctx,c)=>{r.choices[j]={action:c.action,target:c.target};};
                const choose={update};
                const agent=new UtilityAgent(definition,{
                    grow:choose,eat:choose,travel:choose,trade:choose,wait:choose
                },key(i,301+j));
                if (loading && r.agents[j]) agent.restore(r.agents[j]);
                return agent;
            });
        });
    }
    disable(a) {
        stop(a);
        a.renderVisible=false;
        if (!a.setColliderEnabled(false)) throw Error('Cannot park body');
    }
    handoff(i,r,near) {
        for (let j=0;j<2;j++) {
            const a=actor(i,j);
            if (near) {
                if (!a.setColliderEnabled(true)) throw Error('Cannot resume body');
                a.transform={position:r.poses[j]};
                stop(a);
                a.renderVisible=true;
            } else {
                r.poses.push(point(a));
                this.disable(a);
            }
        }
        if (near) r.poses=[];
        r.near=near;
    }
    options(i,j,s) {
        const v=s.vale,p=current(s),list=[option('wait',key(i,301+j),.2)];
        if (j===0) {
            if (entitled(v,v.people[0])) list.push(option('eat',key(i,101),1));
            if (!s.frost && v.stock<capacity) list.push(option('grow',key(i,103),.55));
        } else if (goods(s).grain && hungry(s)) list.push(option('eat',key(i,202),1));
        if (available(s)) {
            const score=j===0?(p.id==='first'?s.plan.goals[0].priority:(trust(s)>.15 ? .8 : .3)):Math.max(0,.05+trust(s));
            if (p.accepted===null) list.push(option('trade',p.id,score));
            else list.push(option('travel',key(i,203+j),score));
        }
        return list;
    }
    step(i,r,physical) {
        const s=r.town,t=s.vale.tick,actions=['wait','wait'],consent=[false,false],arrival=[false,false];
        for (let j=0;j<2;j++) {
            if (t%6===i%6) {
                const agent=this.brains[i][j];
                agent.tick(.1,()=>this.options(i,j,s),this);
                r.agents[j]=agent.snapshot();
            }
            const c=r.choices[j],a=physical?actor(i,j):null;
            if (!c || c.action==='wait' || !this.options(i,j,s).some(o=>o.action===c.action && o.target===c.target)) {
                if (physical) stop(a);
                continue;
            }
            if (c.action==='trade') {
                consent[j]=true;
                if (physical) stop(a);
                continue;
            }
            const there=physical?walk(a,entity(c.target),1/60,6):travel(r.poses[j],this.targets[i][c.target]);
            if (c.action==='travel') {
                consent[j]=true;
                arrival[j]=there;
            } else if (there) actions[j]=c.action;
        }
        advance(s,actions,consent,arrival);
        if (physical) this.state.body++;
        else this.state.abstract++;
    }
    fixedUpdate() {
        const s=this.state,t=++s.tick;
        s.x=s.east?Math.min(spacing*(count-1),s.x+speed):Math.max(0,s.x-speed);
        if (s.east && s.x===spacing*(count-1) && ++s.dwell===240) s.east=false;
        let work=0;
        const before=s.abstract;
        for (let i=0;i<count;i++) {
            const r=s.rows[i],q=schedule(i,t,s.x,r.near,s.full,r.town.vale.tick);
            if (!q.near && r.near) this.handoff(i,r,false);
            for (let n=0;n<q.steps;n++) {
                if (q.near && !r.near && n===q.steps-1) this.handoff(i,r,true);
                this.step(i,r,r.near);
                work++;
            }
        }
        s.peak=Math.max(s.peak,work);
        s.peakRemote=Math.max(s.peakRemote||0,s.abstract-before);
        if (t%60===0) console.log('SURVEY '+JSON.stringify({tick:t,x:s.x,body:s.body,abstract:s.abstract,peak:s.peak,peakRemote:s.peakRemote,
            rows:s.rows.map((r,i)=>({id:r.id,near:r.near,v:r.town.vale,meals:r.town.meals,
                receipts:r.town.lots.map(p=>p.receipt),goal:r.town.plan.goals[0].status,trust:trust(r.town),
                pos:r.near?[point(actor(i,0)),point(actor(i,1))]:r.poses}))}));
    }
    uiUpdate() {
        const s=this.state;
        if (input.pressed('autopilot')) {s.east=!s.east;s.dwell=0;}
        if (input.pressed('raise_social')) s.full=!s.full;
        if (!saves.busy) {
            if (input.pressed('restart')) {scenes.reload();return;}
            if (input.pressed('save_game')) this.request=saves.save(slot);
            else if (input.pressed('load_game')) this.request=saves.load(slot);
        }
        const hud=ui.get('ai_workshop');
        if (!hud) return;
        hud.get('title').text='VALLEY SURVEY   |   '+(s.full?'All detailed':'Scheduled')+'   |   '+(s.east?'East':'West')+
            '\nA tour or reverse   C comparison   K save   L load   R restart';
        // Keep the nearest three towns readable at both supported viewport sizes.
        const first=Math.max(0,Math.min(count-3,Math.round(s.x/spacing)-1));
        hud.get('status').text=s.rows.slice(first,first+3).map((r,i)=>'Town '+(first+i+1)+(r.near?' local':' distant')+
            '   grain '+r.town.vale.stock+'   deliveries '+goods(r.town).sent+'   meals '+r.town.meals.length+
            '   '+r.town.plan.goals[0].status).join('\n');
    }
    presentationUpdate() {
        world.setView({position:{x:this.state.x,y:0,z:25},rotation:{w:1,x:0,y:0,z:0}},60,
            {projection:'orthographic',height:17,near:.01,far:100});
    }
    destroy() {
        this.brains?.forEach(pair=>pair.forEach(a=>a.dispose()));
        world.clearView();
    }
}
