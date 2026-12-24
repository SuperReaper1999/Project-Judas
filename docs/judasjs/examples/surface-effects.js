// Game-owned motor effects. Assign dedicated, unparented emitter objects in Script settings.
// Use buffered audio with Play on start off and/or enabled world-space particles (loop off, initial burst zero).
import {physics, console, time} from 'judas';

export const properties = {
  stride: {type:'number',default:0.8},
  reach: {type:'number',default:1.4},
  firstSurface: {type:'string',default:'wood'},
  firstStep: {type:'entity',default:null},
  firstLanding: {type:'entity',default:null},
  secondSurface: {type:'string',default:'gravel'},
  secondStep: {type:'entity',default:null},
  secondLanding: {type:'entity',default:null},
  defaultStep: {type:'entity',default:null},
  defaultLanding: {type:'entity',default:null},
  traceEffects: {type:'boolean',default:false}
};

/** @param {import('judas').Vec3} a @param {import('judas').Vec3} b */
const dot = (a,b) => a.x*b.x+a.y*b.y+a.z*b.z;

/** @typedef {import('judas').Entity} Entity */
export default class {
  /** @param {import('judas').ScriptContext<{stride:number,reach:number,firstSurface:string,secondSurface:string,firstStep:Entity|null,secondStep:Entity|null,defaultStep:Entity|null,firstLanding:Entity|null,secondLanding:Entity|null,defaultLanding:Entity|null,traceEffects:boolean}>} context */
  constructor({entity,properties}) {
    this.entity=entity;
    this.properties=properties;
    this.state={};

    this.lastTick=-1;
    this.grounded=false;
    this.armed=false;
    this.fall=0;
    this.air=0;
    this.distance=0;
  }
  restore() {
    this.lastTick=-1;
    this.grounded=false;
    this.armed=false;
    this.fall=0;
    this.air=0;
    this.distance=0;
  }

  /** @param {number} dt */
  fixedUpdate(dt) {
    const tick=time.elapsed;
    if(tick===this.lastTick)return;
    this.lastTick=tick;
    const motor=this.entity.character;
    if(!motor || !(dt>0))return;
    const s=motor.state, up=s.up, p=this.properties;
    if(!s.supported){
      this.grounded=false;
      this.distance=0;
      this.air+=dt;
      this.fall=Math.max(this.fall,-dot(s.velocity,up));
      return;
    }
    const landing=!this.grounded && this.armed && this.air>=0.10 && this.fall>=1.5;
    const walking=this.grounded;
    this.grounded=true;
    this.armed=true;
    this.fall=0;
    this.air=0;
    if(walking){
      // Measure the solved motion along the support, excluding platform travel.
      const d=s.actualDisplacement, v=s.supportVelocity;
      const r={x:d.x-v.x*dt,y:d.y-v.y*dt,z:d.z-v.z*dt};
      const normal=dot(r,s.supportNormal);
      const travel=Math.sqrt(Math.max(0,dot(r,r)-normal*normal));
      if(travel<=0.05*dt || travel>20*dt){this.distance=0;return;}
      this.distance+=travel;
      const stride=Math.max(0.15,p.stride);
      if(this.distance<stride)return;
      this.distance%=stride;
    }else if(!landing)return;

    const hit=physics.raycast(this.entity.transform.position,{x:-up.x,y:-up.y,z:-up.z},
      Math.min(10,Math.max(0.05,p.reach)),{ignored:[this.entity],includeSensors:false});
    if(!hit || hit.entityId!==s.supportEntityId || dot(hit.normal,up)<=0)return;
    const name=hit.surface;
    const cue=name && name===p.firstSurface ? (landing?p.firstLanding:p.firstStep) :
      name && name===p.secondSurface ? (landing?p.secondLanding:p.secondStep) :
      (landing?p.defaultLanding:p.defaultStep);
    if(!cue || !cue.valid || cue.id===this.entity.id)return;
    const audio=cue.audio, dust=cue.particles;
    if(!audio && !dust)return;
    cue.transform={position:hit.point};
    let burst=false, played=false;
    if(dust && dust.enabled && !dust.loop && !dust.localSpace && dust.burst===0)
      burst=cue.burst(landing?16:8);
    if(audio && audio.enabled && !audio.streamed && audio.ready){
      try {played=cue.playAudioOneShot();}
      catch(error){if(p.traceEffects)console.log(String(error));}
    }
    if(p.traceEffects)console.log('SURFACE_EFFECT '+JSON.stringify({
      kind:landing?'land':'step',surface:name,body:hit.entityId,cue:cue.id,point:hit.point,played,burst
    }));
  }
}
