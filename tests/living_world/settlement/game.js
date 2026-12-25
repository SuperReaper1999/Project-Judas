import {UtilityAgent,entity,input,scenes,world,ui,saves} from 'judas';
import definition from './community.ai.js';
import {walk} from './walk.js';
import {option} from './routine.js';
import {capacity,cost,entitled} from './harvest.js';
import {create,restore,advance,available,current,goods,trust,hungry} from './settlement.js';

const ids=['301','302'],names=['Vale','Ridge'],stalls=['203','204'],slot='pact';
const stop=id=>entity(id).setKinematicVelocity({x:0,y:0,z:0},{x:0,y:0,z:0});

export default class {
    constructor() {
        this.state={town:null,agents:[]};
        this.request=null;
    }
    start() {
        this.state.town=create();
        this.setup(false);
    }
    restore() {
        this.state.town=restore(this.state.town);
        if (!Array.isArray(this.state.agents) || this.state.agents.length!==2) throw Error('Invalid pact roster');
        this.setup(true);
        console.log('PACT_RESTORED');
    }
    setup(restoring) {
        this.agents=ids.map((id,i)=>{
            const halt=()=>stop(id);
            const update=(dt,_,choice)=>{
                const a=choice.action,k=choice.target;
                if (!this.options(i).some(o=>o.action===a && o.target===k)) {halt();return;}
                if (a==='trade') {this.consent[i]=true;return;}
                const there=walk(entity(id),entity(k),dt,6);
                if (a==='travel') {
                    this.consent[i]=true;
                    this.arrival[i]=there;
                } else if (there) this.actions[i]=a;
            };
            const move={update,stop:halt};
            const agent=new UtilityAgent(definition,{
                grow:move,eat:move,trade:{update},travel:move,wait:{update:halt}
            },names[i]);
            if (restoring) agent.restore(this.state.agents[i]);
            return agent;
        });
    }
    options(i) {
        const s=this.state.town,v=s.vale,p=current(s),list=[option('wait',ids[i],.2)];
        if (i===0) {
            if (entitled(v,v.people[0]) && entity('101')?.valid) list.push(option('eat','101',1));
            if (!s.frost && v.stock<capacity && entity('103')?.valid) list.push(option('grow','103',.55));
        } else if (goods(s).grain && hungry(s) && entity('202')?.valid) list.push(option('eat','202',1));
        if (available(s) && stalls.every(k=>entity(k)?.valid)) {
            const score=i===0?(p.id==='first'?s.plan.goals[0].priority:(trust(s)>.15 ? .8 : .3)):Math.max(0,.05+trust(s));
            if (p.accepted===null) list.push(option('trade',p.id,score));
            else list.push(option('travel',stalls[i],score));
        }
        return list;
    }
    fixedUpdate(dt) {
        const s=this.state.town;
        this.actions=['wait','wait'];
        this.consent=[false,false];
        this.arrival=[false,false];
        for (let i=0;i<2;i++) {
            this.agents[i].tick(dt,()=>this.options(i),this);
            this.state.agents[i]=this.agents[i].snapshot();
        }
        advance(s,this.actions,this.consent,this.arrival);
        if (s.vale.tick%15===0) console.log('PACT '+JSON.stringify({tick:s.vale.tick,s,
            pos:ids.map(id=>entity(id).transform.position),actions:this.agents.map(a=>a.inspection.selected?.action)}));
    }
    uiUpdate() {
        const s=this.state.town;
        if (input.pressed('hurt_guard')) s.closed=!s.closed;
        if (input.pressed('raise_fatigue')) s.frost=!s.frost;
        if (input.pressed('raise_hunger')) s.vale.people[0].hunger=1000;
        if (!saves.busy) {
            if (input.pressed('restart')) {scenes.reload();return;}
            if (input.pressed('save_game')) this.request=saves.save(slot);
            else if (input.pressed('load_game')) this.request=saves.load(slot);
        }
        const hud=ui.get('ai_workshop');
        if (!hud) return;
        const v=s.vale,r=v.people[0],g=goods(s),goal=s.plan.goals[0];
        const action=i=>this.agents[i].inspection.selected?.action??'wait';
        hud.get('title').text='HARVEST PACT   |   Promise '+goal.status+
            (goal.status==='active'?' '+Math.ceil((goal.due-v.tick)/60)+'s':'')+
            '   Road '+(s.closed?'closed':'open')+'   Field '+(s.frost?'frozen':'open')+
            '\nD road   T frost   H Vale hungry   K save   L load   R restart';
        hud.get('status').text='Vale   '+action(0)+'   grain '+v.stock+'   crop '+r.work%cost+'/'+cost+
            '   meals '+r.meals+'   timber '+g.sent+'\nRidge   '+action(1)+'   grain '+g.grain+
            '   meals '+s.meals.length+'   timber '+g.timber+'   trust '+trust(s).toFixed(2)+
            '\n'+(this.request?saves.status(this.request)?.state??'':'');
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
