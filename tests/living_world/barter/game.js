import {UtilityAgent,entity,input,scenes,world,ui,saves} from 'judas';
import definition from './community.ai.js';
import {walk} from './walk.js';
import {option} from './routine.js';
import {createMemory,restoreMemory,advanceMemory,deliver,trustFor} from './memory.js';
import {market,balances,reason,change,settle,restore} from './barter.js';

const ids=['301','302'],groups=['Vale','Ridge'],stalls=['203','204'],slot='market';
const lot='spring-1',deadline=540;
const stop=id=>entity(id).setKinematicVelocity({x:0,y:0,z:0},{x:0,y:0,z:0});

export default class {
    constructor() {
        this.state={lot:null,closed:false,books:[],agents:[]};
        this.request=null;
    }
    start() {
        const s=this.state;
        s.lot=market(lot,groups[0],groups[1],deadline);
        s.books=groups.map((g,i)=>{
            const b=createMemory(g,1,36000);
            deliver(b,1,groups[1-i],'helped',.5);
            return b;
        });
        this.setup(false);
    }
    restore() {
        const s=this.state;
        s.lot=restore(s.lot,lot,groups[0],groups[1],deadline);
        if (s.lot.accepted!==null && s.lot.accepted<=150) throw Error("Premature acceptance");
        if (typeof s.closed!=='boolean' || !Array.isArray(s.agents) || s.agents.length!==2 ||
            !Array.isArray(s.books) || s.books.length!==2) throw Error('Invalid market roster');
        s.books=groups.map((g,i)=>{
            const b=restoreMemory(s.books[i],g,1,36000);
            if (b.tick!==s.lot.tick || b.records.some(r=>r.target!==groups[1-i]) ||
                (s.lot.receipt!==null ? b.sequence!==3 : !(b.sequence===1 || (i===1 && b.sequence===2))))
                throw Error('Market memory mismatch');
            const event=b.sequence===3?s.lot.receipt:b.sequence===1?0:b.records[0]?.tick;
            if ((b.sequence===2 && s.lot.accepted!==null && event<s.lot.accepted) ||
                (event!==undefined && (b.tick-event<36000)!==!!b.records.length) ||
                (b.records.length && (b.records[0].tick!==event ||
                    b.records[0].kind!==['','helped','missed','traded'][b.sequence])))
                throw Error('Invalid market history');
            return b;
        });
        this.setup(true);
        console.log('MARKET_RESTORED');
    }
    setup(restoring) {
        this.agents=ids.map((id,i)=>{
            const halt=()=>stop(id);
            const update=(dt,_,choice)=>{
                if (!this.options(i).some(o=>o.action===choice.action && o.target===choice.target)) {
                    halt();
                    return;
                }
                this.consent[i]=true;
                if (choice.action==='travel') this.arrived[i]=walk(entity(id),entity(stalls[i]),dt,4);
            };
            const agent=new UtilityAgent(definition,{
                trade:{update},travel:{update,stop:halt},wait:{update:halt}
            },groups[i]);
            if (restoring) agent.restore(this.state.agents[i]);
            return agent;
        });
    }
    trust(i) {
        return trustFor(this.state.books[i],groups[1-i]);
    }
    options(i) {
        const s=this.state,p=s.lot,list=[option('wait',ids[i],.4)];
        if (p.tick<150 || reason(p) || s.closed || !stalls.every(k=>entity(k)?.valid)) return list;
        const score=Math.max(0,.25+this.trust(i));
        if (p.accepted===null) list.push(option('trade',lot,score));
        else if (this.trust(0)>.15 && this.trust(1)>.15) list.push(option('travel',stalls[i],score));
        return list;
    }
    fixedUpdate(dt) {
        const s=this.state,p=s.lot,t=p.tick+1;
        this.arrived=[false,false];
        this.consent=[false,false];
        for (const b of s.books) advanceMemory(b,t);
        for (let i=0;i<2;i++) {
            this.agents[i].tick(dt,()=>this.options(i),this);
            s.agents[i]=this.agents[i].snapshot();
        }
        if (settle(p,lot,t,this.consent,this.arrived)) {
            for (let i=0;i<2;i++) deliver(s.books[i],3,groups[1-i],'traded',.2);
            console.log('MARKET_SWAP');
        }
        if (t%15===0) console.log('MARKET '+JSON.stringify({tick:t,p,stock:balances(p),closed:s.closed,
            books:s.books,pos:ids.map(id=>entity(id).transform.position),
            actions:this.agents.map(a=>a.inspection.selected?.action)}));
    }
    uiUpdate() {
        const s=this.state,p=s.lot;
        if (input.pressed('hurt_guard')) s.closed=!s.closed;
        if (input.pressed('raise_hunger')) change(p,'spent');
        if (input.pressed('restock')) change(p,'relief');
        if (!reason(p) && input.pressed('raise_fatigue')) deliver(s.books[1],2,groups[0],'missed',-.8);
        if (!saves.busy) {
            if (input.pressed('restart')) {scenes.reload();return;}
            if (input.pressed('save_game')) this.request=saves.save(slot);
            else if (input.pressed('load_game')) this.request=saves.load(slot);
        }
        const hud=ui.get('ai_workshop');
        if (!hud) return;
        const status=reason(p) || (s.closed?'Road closed':this.trust(1)<=.15?'Ridge refuses':
            p.accepted?'Meeting at market':p.tick<150?'Preparing':'Negotiating');
        hud.get('title').text='MARKET DAY   |   One grain for one timber   |   '+status+
            '\nH use grain   F supply Ridge   T break trust   D road   K save   L load   R restart';
        hud.get('status').text=balances(p).map((r,i)=>groups[i]+'   grain '+r.grain+'   timber '+r.timber+
            '   trust '+this.trust(i).toFixed(2)+'   '+(this.agents[i].inspection.selected?.action??'wait')).join('\n')+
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
