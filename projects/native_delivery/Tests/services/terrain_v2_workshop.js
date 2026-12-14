import Original from './subject.js';
import {navigation,console,world} from 'judas';

export default class extends Original {
    fixedUpdate(dt) {
        super.fixedUpdate(dt);
        this.step = (this.step || 0) + 1;
        // Small independent owners keep publication time out of the query
        // comparison. The gallery's own navigation surface stays intact.
        if (this.step === 2) {
            const source = JSON.stringify({format:'JudasTerrainV2',version:2,
                samplesX:9,samplesZ:9,chunkCells:8,spacing:1,bottom:-4,top:4,edits:[],
                heights:Array(81).fill(0),weights:Array(81).fill([1,0,0,0])});
            this.slope = world.entity('68').terrain;
            this.pit = world.entity('69').terrain;
            const errors = [];
            for (const check of [()=>this.slope.createLandscape('{}'),
                ()=>this.owner.terrain.createLandscape(source),
                ()=>this.pit.brush({x:0,y:0,z:0},{kind:'paint',radius:1}),
                ()=>this.slope.surfaceBrush({x:0,y:0,z:0},{kind:'paint',radius:1,layer:5})]) {
                try { errors.push(check()); } catch(e) { errors.push(e.name); }
            }
            const created = [this.slope.createLandscape(source),this.pit.createLandscape(source)];
            console.log('SERVICE '+JSON.stringify({errors,created}));
        } else if (this.step === 15) {
            const walker = world.entity('65'), agent = walker.navigation;
            const other = navigation.sample({x:66,y:1,z:13},5);
            const prior = navigation.path(walker.transform.position,other.position);
            const changed = world.entity('67').setNavigationLink({
                localStart:{x:5,y:.14,z:0},localEnd:{x:69,y:.14,z:0}});
            agent.stopped = false;
            const requested = agent.setDestination(other.position);
            console.log('SERVICE '+JSON.stringify({destination:other.surface.id,
                disconnected:prior.status!=='complete',changed,requested}));
        } else if (this.step === 18) {
            const walker = world.entity('65'), agent = walker.navigation, state = agent.state;
            // Traversal is script-owned. Only move on the engine's handoff.
            if (state.onLink) walker.transform = {...walker.transform,position:state.linkEnd};
            const completions = [agent.completeLink(),agent.completeLink()];
            const arrived = navigation.sample(walker.transform.position,5);
            console.log('SERVICE '+JSON.stringify({route:state.path.status,handoff:state.link?.id,
                arrived:arrived.surface.id,completions,onLink:agent.state.onLink}));
        } else if (this.step === 19) {
            const add = () => this.slope.surfaceBrush({x:100,y:0,z:0},{kind:'raise',radius:2,strength:.5});
            const dig = () => this.pit.brush({x:-100,y:0,z:0},{kind:'remove',radius:1.5});
            console.log('SERVICE '+JSON.stringify({edits:[add(),add(),dig(),dig()]}));
        } else if (this.step === 50) {
            const published = [this.slope,this.pit].map(owner=>{
                const s = owner.state;
                return [s.ready,s.busy,s.revision,s.samples,s.volumeChunks,s.error];
            });
            console.log('SERVICE '+JSON.stringify({published}));
        }
        if (this.step === 12) {
            const agent = world.entity('65').navigation;
            const obstacle = world.entity('66'), link = world.entity('67');
            const state = agent.state;
            agent.stopped = true;
            const changes = [agent.stopped,agent.completeLink(),agent.clear(),agent.state.hasDestination,
                obstacle.setNavigationObstacle({radius:.75,cylinder:true}),obstacle.navigationObstacle.radius,
                obstacle.setNavigationEnabled('obstacle',true),obstacle.navigationObstacle.enabled,
                link.setNavigationLink({radius:.75,bidirectional:false}),link.navigationLink.bidirectional,
                link.setNavigationEnabled('link',true),link.navigationLink.enabled];
            console.log('SERVICE '+JSON.stringify({status:state.path.status,steering:state.steering,
                moving:state.hasDestination&&!state.stopped,changes}));
        }
        if (this.step !== 6) return;
        const a = {x:0,y:1,z:13}, b = {x:2,y:1,z:13};
        const errors = [];
        for (const run of [()=>navigation.sample(a,0),()=>navigation.path(a,b,{profile:'missing'}),
                           ()=>navigation.raycast(a,b,{excludeAreas:['missing']})]) {
            try { run(); } catch(e) { errors.push(e.name); }
        }
        const start = navigation.sample(a,5), end = navigation.sample(b,5);
        const route = navigation.path(start.position,end.position);
        const ray = navigation.raycast(start.position,end.position);
        const agent = world.entity('65').navigation;
        const configured = agent.configure({speed:2}) && agent.setDestination(end.position);
        console.log('SERVICE '+JSON.stringify({errors,configured,ready:this.owner.terrain.state.ready,
            profiles:navigation.profiles.map(p=>p.id),areas:navigation.areas.map(a=>a.id),
            diagnostics:navigation.errors,surface:start.surface.id,hit:ray?.position,
            excluded:navigation.sample(a,5,{includeAreas:[]}) === null,
            status:route.status,distance:route.distance,corners:route.corners.map(c=>c.position)}));
    }
}
