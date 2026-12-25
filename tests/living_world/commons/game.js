import {UtilityAgent,entity,input,scenes,world,ui,saves} from 'judas';
import definition from './community.ai.js';
import {walk} from './walk.js';
import {createMemory,restoreMemory,advanceMemory,deliver,trustFor} from './memory.js';
import {option} from './routine.js';
import {open,advance,vote,collect,restore} from './commons.js';

const ids=['301','302','303','304'],names=['Mara','Eli','Jo','Ren'],slot='commons';
const terms=s=>({group:'Vale',request:'winter-1',members:ids.slice(0,s.joined?3:2),
    recipient:'304',stock:1,amount:1,start:180,close:255,expires:540});
const stop=()=>entity('304').setKinematicVelocity({x:0,y:0,z:0},{x:0,y:0,z:0});

export default class {
    constructor() {
        this.state={tick:0,joined:true,hungry:false,closed:false,history:null,poll:null,agents:[]};
        this.request=null;
    }
    start() {
        const s=this.state;
        s.history=createMemory('Vale',2,36000);
        deliver(s.history,1,'Ridge','helped',.5);
        this.setup(false);
    }
    restore() {
        const s=this.state;
        s.history=restoreMemory(s.history,'Vale',2,36000);
        if (s.history.tick!==s.tick || !Array.isArray(s.agents) || s.agents.length!==4 ||
            [s.joined,s.hungry,s.closed].some(x=>typeof x!=='boolean') ||
            (s.tick<180 && s.poll!==null)) throw Error('Invalid village state');
        if (s.tick>=180) s.poll=restore(s.poll,terms(s),s.tick);
        this.setup(true);
        console.log('STORE_RESTORED');
    }
    setup(restoring) {
        const s=this.state;
        this.agents=ids.map((id,i)=>{
            const update=(dt,_,choice)=>this.act(i,dt,choice);
            const agent=new UtilityAgent(definition,{
                share:{update},keep:{update},collect:{update,stop},wait:{update:()=>{}}
            },names[i]);
            if (restoring) agent.restore(s.agents[i]);
            return agent;
        });
    }
    options(i) {
        const s=this.state,p=s.poll,id=ids[i],list=[option('wait',id,.05)];
        if (!p) return list;
        if (p.status==='voting' && p.members.includes(id) && s.tick>=180+i*30 &&
            !p.votes.some(v=>v.member===id)) {
            const need=[.2,.95,s.hungry ? .98 : .55][i];
            const goodwill=trustFor(s.history,'Ridge');
            list.push(option('share',p.request,Math.max(0,.4+.6*goodwill)),option('keep',p.request,need));
        }
        if (p.status==='approved' && id===p.recipient && !s.closed && entity('101')?.valid)
            list.push(option('collect','101',1));
        return list;
    }
    act(i,dt,choice) {
        const s=this.state,p=s.poll;
        if (!p) return;
        if (choice.action==='collect') {
            if (p.status!=='approved' || s.closed || !entity('101')?.valid) {stop();return;}
            if (walk(entity(ids[i]),entity('101'),dt,4) && collect(p,p.request,ids[i]))
                console.log('STORE_TRANSFER');
        } else vote(p,choice.target,ids[i],choice.action==='share');
    }
    fixedUpdate(dt) {
        const s=this.state,t=++s.tick;
        advanceMemory(s.history,t);
        if (t===180) s.poll=open(terms(s));
        if (s.poll) advance(s.poll,t);
        for (let i=0;i<4;i++) {
            this.agents[i].tick(dt,()=>this.options(i),this);
            s.agents[i]=this.agents[i].snapshot();
        }
        if (t%15===0) console.log('STORE '+JSON.stringify({tick:t,poll:s.poll,
            pos:entity('304').transform.position,actions:this.agents.map(a=>a.inspection.selected?.action)}));
    }
    uiUpdate() {
        const s=this.state;
        if (!s.poll && input.pressed('raise_social')) s.joined=!s.joined;
        if (!s.poll && input.pressed('raise_hunger')) s.hungry=true;
        if (input.pressed('hurt_guard')) s.closed=!s.closed;
        if (!s.poll && input.pressed('raise_fatigue')) deliver(s.history,2,'Ridge','missed',-.7);
        if (!saves.busy) {
            if (input.pressed('restart')) {scenes.reload();return;}
            if (input.pressed('save_game')) this.request=saves.save(slot);
            else if (input.pressed('load_game')) this.request=saves.load(slot);
        }
        const hud=ui.get('ai_workshop');
        if (!hud) return;
        const p=s.poll;
        hud.get('title').text='VALE   |   Give our last ration to Ren from Ridge?   |   '+(s.closed?'Closed':'Open')+
            '\nC membership   H hungry Jo   T lower trust   D door   K save   L load   R restart';
        hud.get('status').text=names.slice(0,3).map((name,i)=>{
            const v=p?.votes.find(b=>b.member===ids[i]);
            return name+' '+(v?(v.share?'share':'keep'):i===2&&!s.joined?'guest':'-');
        }).join('   |   ')+'\n'+(p?p.status:'Vote in '+Math.ceil((180-s.tick)/60)+'s')+
            '   Store '+(p?.stock??1)+'   Ren '+(p?.received??0)+'   Trust '+trustFor(s.history,'Ridge').toFixed(2)+
            (s.hungry?'   Jo hungry':'')+'\n'+(this.request?saves.status(this.request)?.state??'':'');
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
