import {world, console, physics} from 'judas';
export const properties = {
    A:{type:'number',default:.55}, B:{type:'number',default:1},
    adapt:{type:'boolean',default:true}, moving:{type:'boolean',default:false}, obstacle:{type:'boolean',default:false}
};
const bones = ['Pivot','Cranial','UpperArmA','UpperArmB','ForearmA','ForearmB',
               'HandA','HandB','ThighA','ThighB','ShinA','ShinB','SoleA','SoleB'];

function log(key, value) {
    console.log(key+' '+JSON.stringify(value));
}

function chain(side) {
    return {upper:'Thigh'+side, lower:'Shin'+side, foot:'Sole'+side,
            contactOffset:[0,-.041,0], halfExtents:[.069,.042,.155],
            patches:[{offset:[0,-.041,0],normal:[0,-1,0],radius:.18}]};
}

function region(id, joints, stiffness, damping, maxTorque, effortWeight=1) {
    return {id,joints,stiffness,damping,maxTorque,effortWeight};
}

function configure(r, trial) {
    const regions = [region('ends',['HandA','HandB','Cranial'],1250,40,100)];
    for (const side of ['A','B']) {
        const weight = trial[side];
        regions.push(region('upper'+side,['UpperArm'+side],4200,160,310,weight));
        regions.push(region('lower'+side,['Forearm'+side],3500,95,230,weight));
    }
    regions.push(region('hip',['ThighA','ThighB'],5500,250,400));
    regions.push(region('knees',['ShinA','ShinB'],4800,180,340));
    regions.push(region('feet',['SoleA','SoleB'],3800,130,285));
    if (!r.configurePhysical({solverDrives:true,regions})) throw Error('drive configuration');
}

function clearance(actor, floor, root, side) {
    const r = actor.ragdoll;
    // Query the actual surface below the pivot. A different collider
    // cannot substitute for the body carrying the measured hand loads.
    const ignored = [actor];
    for (const name of bones) ignored.push(r.body(name));
    const ground = physics.raycast(root,{x:0,y:-1,z:0},1.2,{ignored});
    if (!ground || ground.entityId!==floor.id) return 'wrong-support';
    const status = r.recoveryStatus({position:[root.x,ground.point.y,root.z],rotation:[0,0,0,1]});
    if (status !== 'ready') return status;
    ignored.push(floor);
    const hand = r.body('Hand'+side).transform.position;
    const hit = physics.sphereCast(hand,.18,{x:0,y:1,z:0},.42,{ignored});
    return hit ? 'hand-blocked' : 'ready';
}

export default class Civilian {
    constructor({entity,properties}) {
        this.trial = properties;
        this.actor = entity;
        this.state = {frame:0, rest:0, stable:0, loaded:0, missing:0};
    }
    restore() { log('restored',this.state); }
    presentationUpdate() {
        world.setView({position:{x:3.12,y:1.38+(this.state.viewOffset??0),z:-2.08},rotation:{x:-.048,y:.839,z:.075,w:.537}});
    }
    release(reason) {
        this.state.released = this.state.frame;
        log('release',[this.state.frame,reason]);
        this.actor.ragdoll.setMode('passive',{motorHandoff:true});
    }
    fixedUpdate() {
        const e = this.actor, a = e.animation, r = e.ragdoll, s = this.state;
        if (!a.info.ready) return;
        const trial = this.trial;
        const t = s.frame++, floor = world.entity('1');
        if (t === 0) {
            log('trial',trial);
            this.state.viewOffset = e.transform.position.y;
            configure(r,trial);
            return;
        }
        if (s.released) {
            if (t === s.released+4 || t%60 === 0)
                log('passive',[t,r.physicalState.mode,r.physicalState.drives.map(d=>d.torque)]);
            return;
        }
        if (t < 20) return;
        if (t === 20) {
            r.setMode('passive',{motorHandoff:true});
            return;
        }
        const root = a.jointTransform('Pivot','world').position;
        if (!s.rise) {
            if (!r.active) return;
            if (!s.impulse) {
                // Same single passive backward perturbation as the lab fall.
                r.body('Cranial').applyImpulse({x:0,y:0,z:35});
                s.impulse = true;
            }
            const body = r.body('Pivot'), q = body.transform.rotation;
            const v = body.velocity, w = body.angularVelocity;
            const speed = Math.hypot(v.x,v.y,v.z), spin = Math.hypot(w.x,w.y,w.z);
            let load = 0;
            for (const joint of bones) load += r.contactImpulse(joint,floor);
            const facing = 2*(q.w*q.x-q.y*q.z);
            const braceLoad = r.contactImpulse(trial.A<trial.B ? 'HandB':'HandA',floor);
            log('fall',[t,root.x,root.y,root.z,facing,load,speed,spin,braceLoad]);
            s.rest = load>4 && speed<.12 && spin<.45 ? s.rest+1 : 0;
            s.planted = braceLoad>.02 ? (s.planted??0)+1 : 0;
            if (t>320) return this.release('unstable');
            if (s.rest<18) return;
            if (facing<.75) return this.release('orientation');
            s.weak = trial.A<trial.B ? 'A' : 'B';
            s.brace = s.weak==='A' ? 'B' : 'A';
            if (!(trial[s.weak]>=.55 && trial[s.weak]<1 && trial[s.brace]===1))
                return this.release('strength');
            if (floor.motionType!=='static' || s.planted<4) return this.release('support');
            const status = clearance(e,floor,root,s.brace);
            log('initial',[status,braceLoad]);
            if (status!=='ready') return this.release(status);

            s.rise = t;
            const clip = trial.adapt ? 'Reach'+s.weak : 'BackRise';
            log('start',[t,s.weak,s.brace,clip]);
            a.play(clip);
            // Test scenery moves under its own kinematic command after the fall.
            if (trial.obstacle) {
                const post = world.entity('2');
                if (!post.setMotionType('kinematic') || !post.moveKinematic({
                    position:{x:.45,y:.32,z:.70}, rotation:{x:0,y:0,z:0,w:1}},1)) throw Error('post motion');
            }
            a.loop = false;

            r.setMode('active',{motorHandoff:true});
            return;
        }
        const k = t-s.rise;
        log('pivot',[k,root.x,root.y,root.z]);
        if (!r.active) {
            if (!s.done) throw Error('lost articulation');
            const m = e.character, p = e.transform.position;
            if (k===s.done+22) a.play('Walk');
            m.velocity = {x:0,y:m.velocity.y,z:k>=s.done+22 && k<s.done+95 ? -.85 : 0};
            if (k===s.done+95) a.play('Idle');
            const state = m.state;
            log('motor',[k,p.x,p.y,p.z,state.supported,a.info.clip,state.supportEntityId]);
            return;
        }
        const q = r.body('Pivot').transform.rotation;
        const up = 1-2*(q.x*q.x+q.z*q.z);
        const loads = ['HandA','HandB','SoleA','SoleB'].map(j=>r.contactImpulse(j,floor));
        const [l,h,left,right] = loads;
        const hand = r.body('Hand'+s.brace).transform.position;
        const torques = r.physicalState.drives.filter(d=>d.region.startsWith('upper') ||
            d.region.startsWith('lower')).map(d=>[d.region,d.torque]);
        log('rise',[k,up,l,h,left,right,hand.x,hand.y,hand.z,torques]);
        if (loads.some(x=>x===null)) return this.release('contact');
        if (floor.motionType!=='static') {
            log('moving',[k,floor.motionType,floor.velocity.x]);
            return this.release('support');
        }
        // This fixture can invalidate support after the brace is admitted.
        if (trial.moving && k===109) {
            if (!floor.setMotionType('kinematic') || !floor.setKinematicVelocity({x:.35,y:0,z:0}))
                throw Error('floor motion');
        }
        if (k>=60 && k<105 && !s.admitted) {
            const load = s.brace==='A' ? l : h;
            s.loaded = load>.1 ? s.loaded+1 : 0;
            if (s.loaded===4) {
                const status = clearance(e,floor,root,s.brace);
                log('admit',[k,status,s.brace,load]);
                if (status!=='ready') return this.release(status);
                s.admitted = true;
            }
        }
        if (k>=105 && !s.admitted) return this.release('no-brace');
        if (k===75 || k===105) {
            const status = clearance(e,floor,root,s.brace);
            log('sweep',[k,status]);
            if (status!=='ready') return this.release(status);
        }
        // Preserve the original two-hand press, foot feedback and handover.
        s.missing = k>=115 && k<150 && Math.min(l,h)<.02 && l+h+left+right>1 ? s.missing+1 : 0;
        if (s.missing>=8) return this.release('lost-palm');
        if (k>350) return this.release('timeout');
        if (k>=160 && !s.transferred && left+right>1) {
            s.transferred = true;
            r.configureBalance({chains:[chain('A'),chain('B')],positionResponse:1,velocityResponse:.31,maximumLean:.31});
        }
        if (s.transferred && !s.balancing && up>.8 && left>0 && right>0) {
            s.balancing = true;
            r.configureBalance({chains:[chain('A'),chain('B')],positionResponse:2.5,velocityResponse:.7,maximumLean:.31});
        }
        const height = root.y-(r.body('SoleA').transform.position.y+r.body('SoleB').transform.position.y)*.5;
        s.stable = k>275 && up>.985 && left>0 && right>0 && Math.abs(height-.94)<.035 ? s.stable+1 : 0;
        if (s.stable===24) {
            const placement = {position:[root.x,root.y-.98,root.z],rotation:[0,0,0,1]};
            const status = r.recoveryStatus(placement);
            log('returnCheck',[k,status]);
            if (status!=='ready') return this.release(status);
            r.setMode('animation',{resumeMotor:true,maxRecoveryDistance:1.1,fade:.32,placement});
            s.done = k;
        }
    }
}
