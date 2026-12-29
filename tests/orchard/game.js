import {AISenses, UtilityAgent, console, entity, input, saves, ui, world} from 'judas';

export const properties = {full:{type:'boolean',default:false}, audit:{type:'boolean',default:false}};
const definition = {version:1, name:'Picker', interval:.01, actions:[
    {id:'deliver', considerations:[{fact:'ready'}]},
    {id:'return', considerations:[{fact:'empty'}]},
    {id:'wait', weight:.1, considerations:[{fact:'idle'}]}
]};
const zero = {x:0,y:0,z:0};

export default class {
    constructor({properties}) {
        this.options = properties;
        this.state = {tick:0, open:true, calls:0, candidates:0, peak:0, crates:0, workers:[]};
        this.brains = [];
        this.actors = [];
        this.bins = [];
    }
    start() {
        for (let i=0; i<32; i++)
            this.state.workers.push({last:0, step:0, loaded:false, action:'wait', count:0, brain:null});
        this.connect();
    }
    restore() {
        this.connect();
        if (this.options.audit) {
            const brains = this.brains.map(b=>b.snapshot());
            console.log('ORCHARD_RESTORE '+JSON.stringify([this.state,brains]));
        }
    }
    connect() {
        this.sensor = new AISenses({interval:0,maxResults:1,maxCandidates:1,maxRaycasts:0});
        for (let i=0; i<32; i++) {
            const brain = new UtilityAgent(definition, {}, 'Picker '+i, 32);
            const w = this.state.workers[i];
            if (w.brain) brain.restore(w.brain);
            this.brains.push(brain);
            this.actors.push(entity(String(200+i)));
            this.bins.push(entity(String(100+i)).transform.position);
        }
    }
    decide(i, w, dt) {
        const s = this.state;
        const scan = this.sensor.sample(this.bins[i], .15, {planar:true});
        if (scan.truncated || scan.cached || scan.raycasts || scan.queryCandidates>1 ||
            (scan.targets.length && scan.targets[0].entityId!==String(100+i)))
            throw Error('Unexpected market bin '+i);
        s.calls++;
        s.candidates += scan.candidatesConsidered;
        const result = this.brains[i].tick((s.tick-w.last)*dt, [
            {action:'deliver',target:String(100+i),facts:{ready:w.loaded && scan.targets.length?1:0}},
            {action:'return',target:String(60+i),facts:{empty:!w.loaded && w.step>0?1:0}},
            {action:'wait',facts:{idle:1}}
        ]);
        w.action = result.selected.action;
        w.brain = this.brains[i].snapshot();
        w.last = s.tick;
    }
    fixedUpdate(dt) {
        const s = this.state;
        s.tick++;
        const before = s.calls;
        for (let i=0; i<32; i++) {
            const w = s.workers[i];
            const due = (s.tick-1)%4===i%4;
            if (w.step===24 && w.loaded) {
                const p = this.actors[i].transform.position;
                if (Math.abs(this.bins[i].x-p.x-.6)>.005) throw Error('Delivery missed its bin');
                w.loaded = false;
                w.count++;
                s.crates++;
            }
            // Each crew accepts orders on its own shift. Round trips take
            // 48 steps, so arrival and unloading always precede a shift.
            if (due && w.step===0 && s.open) w.loaded = true;
            if (due || this.options.full) this.decide(i,w,dt);
            if (s.tick-w.last>3) throw Error('Missed picker deadline');
            const direction = w.action==='deliver'?1:w.action==='return'?-1:0;
            this.actors[i].setKinematicVelocity({x:direction*.0625/dt,y:0,z:0},zero);
            w.step += direction;
            if (w.step<0 || w.step>24) throw Error('Picker left lane');
        }
        s.peak = Math.max(s.peak,s.calls-before);
        if (s.peak>(this.options.full?32:8)) throw Error('Work budget exceeded');
        if (s.tick%12===0) {
            const rows = s.workers.map((w,i)=>[w.step,w.loaded,w.action,w.count,this.actors[i].transform.position.x]);
            console.log('ORCHARD '+JSON.stringify([s.tick,s.open,s.calls,s.candidates,s.peak,s.crates,rows]));
        }
        if (this.options.audit && (s.tick>=80 || s.tick%12===0))
            console.log('ORCHARD_STATE '+JSON.stringify(s));
    }
    update() {
        const s = this.state;
        if (input.pressed('market')) s.open = !s.open;
        if (!saves.busy) {
            if (input.pressed('save_game')) this.request = saves.save('orchard');
            else if (input.pressed('load_game')) this.request = saves.load('orchard');
        }
        const hud = ui.get('ai_workshop');
        if (!hud) return;
        hud.get('title').text = 'ORCHARD SHIFT    /    32 pickers    /    '+(s.open?'Market open':'Finishing current orders')+
            '\nF   Toggle new orders       K   Save       L   Load';
        hud.get('status').text = 'Crates delivered    '+s.crates+'      |      '+(this.options.full?'Full detail':'Staggered crews')+
            '\nPeak decisions per step    '+s.peak+'      |      Bin checks    '+s.calls+
            '\n'+(this.request?saves.status(this.request)?.state??'':'Orange  /  orchard       Blue  /  market bins');
    }
    presentationUpdate() {
        world.setView({position:{x:0,y:0,z:25},rotation:{w:1,x:0,y:0,z:0}},60,
                      {projection:'orthographic',height:17,near:.01,far:100});
    }
    destroy() {
        for (const brain of this.brains) brain.dispose();
        this.sensor?.dispose();
        world.clearView();
    }
}
