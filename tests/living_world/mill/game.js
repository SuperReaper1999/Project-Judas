import {entity,input,world,ui,saves,scenes} from 'judas';
import Survey from './survey.js';
import {create,restore as restoreTown,advance,goods,trust,current} from './settlement.js';
import {schedule,count,spacing,speed,travel} from './schedule.js';

const pairs=6;
const key=(i,n)=>String(1000*i+n);
const district=i=>i%count;
const planar=p=>({x:p.x,y:p.z});

export default class MillSurvey extends Survey {
    start() {
        for (let i=0;i<pairs;i++) this.state.rows.push({id:key(i,301),near:true,town:create(),
            poses:[],agents:[],choices:[null,null],detailedMoves:[0,0],distantMoves:[0,0],returns:0});
        this.bind(false);
    }
    restoreTown(i,data) {return restoreTown(data);}
    restore() {
        const s=this.state;
        if (!Number.isSafeInteger(s.tick)||s.tick<0||s.rows.length!==pairs||
            !Number.isFinite(s.x)||s.x<0||s.x>spacing*(count-1)||
            !Number.isInteger(s.dwell)||s.dwell<0||s.dwell>60||
            typeof s.east!=='boolean'||typeof s.full!=='boolean') throw Error('Invalid mill survey');
        s.rows.forEach((r,i)=>{
            r.town=this.restoreTown(i,r.town);
            if(r.id!==key(i,301)||typeof r.near!=='boolean'||r.choices.length!==2||
                r.poses.length!==(r.near?0:2)||
                r.poses.some(p=>![p.x,p.y,p.z].every(Number.isFinite)||
                    Math.abs(p.x-district(i)*spacing)>11||Math.abs(p.z-(i<3?-5:5))>4||
                    Math.abs(p.y-.74)>.12)) throw Error('Invalid saved lane');
            schedule(district(i),s.tick+1,s.x,r.near,s.full,r.town.vale.tick);
        });
        this.bind(true);
        console.log('MILL_RESTORED '+s.tick);
    }
    bind(loading) {
        this.setup(loading);
        this.people=this.state.rows.map((r,i)=>[0,1].map(j=>{
            const body=entity(key(i,301+j));
            const parts=[body,...[0,1,2,3].map(k=>entity(key(i,500+4*j+k)))];
            if (!r.near) for(const part of parts) part.renderVisible=false;
            return {body,motor:body.character,parts};
        }));
    }
    change(i,r,near) {
        for(let j=0;j<2;j++) {
            const {body,motor,parts}=this.people[i][j];
            if(near) {
                body.transform={position:r.poses[j]};
                motor.enabled=true;
            } else {
                r.poses.push(body.transform.position);
                motor.enabled=false;
            }
            for(const part of parts) part.renderVisible=near;
        }
        if(near){r.poses=[];r.returns++;}
        r.near=near;
    }
    step(i,r,physical) {
        const s=r.town,t=s.vale.tick,actions=['wait','wait'],consent=[false,false],arrivals=[false,false];
        for(let j=0;j<2;j++) {
            const candidates=this.options(i,j,s);
            if(t%6===i) {
                const brain=this.brains[i][j];
                brain.tick(.1,()=>candidates,this);
                r.agents[j]=brain.snapshot();
            }
            const c=r.choices[j];
            if (!c||c.action==='wait'||!candidates.some(o=>o.action===c.action&&o.target===c.target)) continue;
            if(c.action==='trade'){consent[j]=c.target===current(s).id;continue;}
            const {body,motor}=this.people[i][j];
            const p=physical?body.transform.position:r.poses[j], next=planar(p);
            const at=travel(next,planar(this.targets[i][c.target]));
            if(!at) {
                if(physical) {
                    if(!motor.displace({x:next.x-p.x,y:0,z:next.y-p.z})) throw Error('Motor declined lane movement');
                    r.detailedMoves[j]++;
                } else {
                    p.x=next.x;p.z=next.y;r.distantMoves[j]++;
                }
            }
            const arrived=at&&(!physical||motor.supported);
            if(c.action==='travel'){consent[j]=c.target===key(i,203+j);arrivals[j]=consent[j]&&arrived;}
            else if(arrived) actions[j]=c.action;
        }
        advance(s,actions,consent,arrivals);
        if(physical)this.state.body++;else this.state.abstract++;
    }
    updateCamera() {
        const s=this.state;
        s.x=s.east?Math.min(spacing*(count-1),s.x+speed):Math.max(0,s.x-speed);
        if(s.east && s.x===spacing*(count-1) && ++s.dwell===60)s.east=false;
    }
    fixedUpdate() {
        const s=this.state,t=++s.tick;
        this.updateCamera();
        let work=0;
        s.rows.forEach((r,i)=>{
            const q=schedule(district(i),t,s.x,r.near,s.full||r.requiresDetail,r.town.vale.tick);
            if(!q.near&&r.near&&this.people[i].every(p=>p.motor.supported))this.change(i,r,false);
            // A still-settling motor remains fully simulated until its next eligible slot.
            const steps=r.near?t-r.town.vale.tick:q.steps;
            for(let n=0;n<steps;n++){
                this.step(i,r,r.near);
                work++;
            }
            // Finish the distant clock before waking the capsule. Its support query is
            // fresh after this physics step, in time for the next local action.
            if(q.near&&!r.near)this.change(i,r,true);
        });
        s.peak=Math.max(s.peak,work);
    }
    report() {
        const s=this.state;
        console.log('MILL '+JSON.stringify({tick:s.tick,x:s.x,full:s.full,body:s.body,abstract:s.abstract,peak:s.peak,
            rows:s.rows.map((r,i)=>({near:r.near,returns:r.returns,physical:r.detailedMoves,remote:r.distantMoves,
                town:r.town,choices:r.choices,agents:r.agents,pos:r.near?this.people[i].map(p=>p.body.transform.position):r.poses,
                supported:r.near?this.people[i].map(p=>p.motor.supported):[]}))}));
    }
    uiUpdate() {
        const s=this.state;
        if(input.pressed('restock'))this.report();
        if(input.pressed('raise_fatigue')) {
            const d=Math.round(s.x/spacing);
            if(Math.abs(s.x-d*spacing)<=16) {
                for(const r of [s.rows[d],s.rows[d+count]]) r.town.frost=!r.town.frost;
            }
        }
        if(input.pressed('autopilot')){s.east=!s.east;s.dwell=0;}
        if(input.pressed('raise_social'))s.full=!s.full;
        if(!saves.busy){
            if(input.pressed('restart')){scenes.reload();return;}
            if(input.pressed('save_game'))saves.save('mill');
            else if(input.pressed('load_game'))saves.load('mill');
        }
        const hud=ui.get('ai_workshop');if(!hud)return;
        hud.get('title').text='MILL SURVEY   |   '+(s.full?'All detailed':'Scheduled')+'   |   12 residents\nA tour/reverse   T local frost   C compare   F inspect   K/L save/load   R restart';
        hud.get('status').text=['West','Central','East'].map((name,d)=>{
            const pair=[s.rows[d],s.rows[d+3]],sum=fn=>pair.reduce((n,r)=>n+fn(r.town),0);
            return name+' mill'+(pair[0].town.frost?' [frost]':'')+'   |   pantry '+sum(a=>a.vale.stock)+'   deliveries '+sum(a=>goods(a).sent)+
                '   meals '+sum(a=>a.meals.length+a.vale.people[0].meals)+'   trust '+trust(pair[0].town).toFixed(2);
        }).join('\n');
    }
    presentationUpdate() {
        world.setView({position:{x:this.state.x,y:10,z:20},rotation:{w:.973249,x:-.229753,y:0,z:0}},50,
            {projection:'orthographic',height:18,near:.1,far:90});
    }
}
