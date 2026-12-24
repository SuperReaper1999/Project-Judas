import {UtilityAgent,entity,input,world,ui,saves} from 'judas';
import definition from './community.ai.js';
import {createMemory, restoreMemory, advanceMemory, trustFor, deliver} from './memory.js';
import {walk} from './walk.js';

const ids = ['301','302'];
const stand = '101';
const slot = 'community';
const capacity = 2;
const lifetime = 3600; // fixed ticks
const zero = {x:0,y:0,z:0};

export default class {
    constructor() {
        this.state = {books:[], brains:[]};
        this.agents = [];
        this.request = null;
    }
    start() {
        this.state.books = ids.map(id => createMemory(id,capacity,lifetime));
        // A scripted gift to Mara alone. No global observer, no reward in restore().
        deliver(this.state.books[0],1,stand,'meal',.8);
        this.setup(false);
    }
    restore() {
        const s = this.state;
        if (!Array.isArray(s.books) || s.books.length!==2 || !Array.isArray(s.brains) ||
            s.brains.length!==2) throw Error('Invalid community snapshot');
        s.books = ids.map((id,i)=>restoreMemory(s.books[i],id,capacity,lifetime));
        this.setup(true);
        console.log('COMMUNITY_RESTORED');
    }
    setup(restoring) {
        this.agents = ids.map((id,i)=>{
            const actor = entity(id);
            const stop = ()=>actor.setKinematicVelocity(zero,zero);
            const agent = new UtilityAgent(definition,{
                assist:{update:dt=>{
                    const goal = entity(stand);
                    if (goal?.valid) walk(actor,goal,dt);
                    else stop();
                },stop},
                wait:{update:stop}
            },i===0?'Mara':'Eli');
            if (restoring) agent.restore(this.state.brains[i]);
            this.state.brains[i] = agent.snapshot();
            return agent;
        });
    }
    fixedUpdate(dt) {
        const books = this.state.books;
        for (let i=0;i<ids.length;i++) {
            const book = books[i];
            advanceMemory(book,book.tick+1);
            this.agents[i].tick(dt,()=>[
                {action:'assist',target:stand,facts:{trust:trustFor(book,stand)},
                 eligible:!!entity(stand)?.valid,reason:'Canteen removed'},
                {action:'wait',target:ids[i],facts:{available:1}}
            ],this);
            this.state.brains[i] = this.agents[i].snapshot();
        }
        if (books[0].tick%30===0) console.log('COMMUNITY '+JSON.stringify({
            books, present:!!entity(stand)?.valid,
            decisions:this.agents.map(a=>a.inspection.selected?.action),
            positions:ids.map(id=>entity(id).transform.position.x)
        }));
    }
    uiUpdate() {
        const book = this.state.books[0];
        if (input.pressed('raise_hunger') && entity(stand)?.valid)
            deliver(book,2,stand,'supplies',.1);
        if (input.pressed('restock'))
            console.log('REDELIVERY '+deliver(book,1,stand,'meal',.8));
        if (input.pressed('raise_social')) {
            deliver(book,Math.max(3,book.sequence+1),'102','greeting',.1);
            deliver(book,book.sequence+1,'103','greeting',.1);
        }
        if (input.pressed('hurt_guard') && entity(stand)?.valid) entity(stand).destroy();
        if (!saves.busy) {
            if (input.pressed('save_game')) this.request=saves.save(slot);
            else if (input.pressed('load_game')) this.request=saves.load(slot);
        }
        const hud=ui.get('ai_workshop');
        if (!hud) return;
        hud.get('title').text='LITTLE HAVEN  /  The west canteen gave Mara a meal. Eli received nothing.\n'+
            'H supplies   K save   L load   F replay meal   D remove canteen   C two encounters';
        const line=i=>(i===0?'Mara':'Eli')+'   '+(this.agents[i].inspection.selected?.action??'choosing')+
            '   |   trust '+trustFor(this.state.books[i],stand).toFixed(2)+
            '   |   memories '+this.state.books[i].records.length+'/'+capacity;
        hud.get('status').text=line(0)+'\n'+line(1)+'\n'+
            (this.request?saves.status(this.request)?.state??'':'Trust fades with simulation time.');
    }
    presentationUpdate() {
        world.setView({position:{x:0,y:0,z:25},rotation:{w:1,x:0,y:0,z:0}},60,
                      {projection:'orthographic',height:17,near:.01,far:100});
    }
    destroy() {
        for (const agent of this.agents) agent.dispose();
        world.clearView();
    }
}
