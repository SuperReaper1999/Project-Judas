import {UtilityAgent,entity,input,scenes,world,ui,saves} from 'judas';
import definition from './community.ai.js';
import {walk} from './walk.js';
import {option} from './routine.js';
import {capacity,cost,village,restore,entitled,settle} from './harvest.js';

const ids=['301','302'],names=['Mara','Eli'],plots=['103','104'],stores=['101','102'],slot='harvest';
const stop=id=>entity(id).setKinematicVelocity({x:0,y:0,z:0},{x:0,y:0,z:0});

export default class {
    constructor() {
        this.state={ledger:null,closed:false,agents:[]};
        this.request=null;
    }
    start() {
        const v=village(ids);
        v.people[0].hunger=470;
        v.people[1].hunger=850;
        this.state.ledger=v;
        this.setup(false);
    }
    restore() {
        const s=this.state;
        s.ledger=restore(s.ledger,ids);
        if (typeof s.closed!=='boolean' || !Array.isArray(s.agents) || s.agents.length!==2)
            throw Error('Invalid harvest roster');
        this.setup(true);
        console.log('HARVEST_RESTORED');
    }
    setup(restoring) {
        this.agents=ids.map((id,i)=>{
            const halt=()=>stop(id);
            const update=(dt,_,choice)=>{
                const site=entity(choice.target);
                if (!site?.valid || !this.options(i).some(o=>o.action===choice.action && o.target===choice.target)) {
                    halt();
                    return;
                }
                if (walk(entity(id),site,dt,4)) this.arrivals[i]=choice.action;
            };
            const agent=new UtilityAgent(definition,{
                grow:{update,stop:halt},eat:{update,stop:halt},wait:{update:halt}
            },names[i]);
            if (restoring) agent.restore(this.state.agents[i]);
            return agent;
        });
    }
    options(i) {
        const s=this.state,v=s.ledger,r=v.people[i],list=[option('wait',r.id,.1)];
        if (entitled(v,r) && entity(stores[i])?.valid) list.push(option('eat',stores[i],1));
        if (!s.closed && v.stock<capacity && entity(plots[i])?.valid)
            list.push(option('grow',plots[i],v.stock===0 ? .9 : .5));
        return list;
    }
    fixedUpdate(dt) {
        const s=this.state,v=s.ledger;
        this.arrivals=['wait','wait'];
        for (let i=0;i<ids.length;i++) {
            this.agents[i].tick(dt,()=>this.options(i),this);
            s.agents[i]=this.agents[i].snapshot();
        }
        settle(v,v.tick+1,this.arrivals,s.closed);
        if (v.tick%15===0) console.log('HARVEST '+JSON.stringify({tick:v.tick,v,closed:s.closed,
            pos:ids.map(id=>entity(id).transform.position),actions:this.agents.map(a=>a.inspection.selected?.action)}));
    }
    uiUpdate() {
        const s=this.state,v=s.ledger;
        if (input.pressed('hurt_guard')) s.closed=!s.closed;
        if (input.pressed('raise_hunger')) v.people.forEach(r=>{r.hunger=1000;});
        if (!saves.busy) {
            if (input.pressed('restart')) {scenes.reload();return;}
            if (input.pressed('save_game')) this.request=saves.save(slot);
            else if (input.pressed('load_game')) this.request=saves.load(slot);
        }
        const hud=ui.get('ai_workshop');
        if (!hud) return;
        hud.get('title').text='VALE   |   Pantry '+v.stock+'/'+capacity+'   |   '+
            (v.stock===0?'Shortage':v.stock===capacity?'Full':'Available')+'   |   Plots '+(s.closed?'closed':'open')+
            '\nH both hungry   D toggle plots   K save   L load   R restart';
        hud.get('status').text=v.people.map((r,i)=>names[i]+'   '+(this.agents[i].inspection.selected?.action??'wait')+
            '   hunger '+Math.floor(r.hunger/10)+'%   crop '+r.work%cost+'/'+cost+'   grown '+Math.floor(r.work/cost)+
            '   eaten '+r.meals).join('\n')+'\n'+(this.request?saves.status(this.request)?.state??'':'');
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
