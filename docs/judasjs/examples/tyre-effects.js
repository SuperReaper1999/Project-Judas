// Attach to a Wheel. Use dedicated unparented emitter objects for this wheel.
// No torque, braking, friction or gameplay changes. A blank slot stays silent.
import {console, time} from 'judas';

export const properties = {
  spacing: {type:'number',default:0.8},
  skidSpeed: {type:'number',default:2},
  firstSurface: {type:'string',default:'wood'},
  firstRoll: {type:'entity',default:null},
  firstSkid: {type:'entity',default:null},
  secondSurface: {type:'string',default:'gravel'},
  secondRoll: {type:'entity',default:null},
  secondSkid: {type:'entity',default:null},
  defaultRoll: {type:'entity',default:null},
  defaultSkid: {type:'entity',default:null},
  traceEffects: {type:'boolean',default:false}
};

/** @typedef {import('judas').Entity} Entity */
/** @typedef {{spacing:number,skidSpeed:number,firstSurface:string,secondSurface:string,
 * firstRoll:Entity|null,firstSkid:Entity|null,secondRoll:Entity|null,secondSkid:Entity|null,
 * defaultRoll:Entity|null,defaultSkid:Entity|null,traceEffects:boolean}} Settings */
export default class {
  /** @param {import('judas').ScriptContext<Settings>} context */
  constructor({entity,properties}) {
    this.entity=entity;
    this.properties=properties;
    this.state={};
    this.lastTick=-1;
    this.nextCue=0;
    this.distance=0;
    this.body='';
    this.previous={x:0,y:0,z:0};
  }
  restore(){
    this.lastTick=-1;
    this.nextCue=0;
    this.distance=0;
    this.body='';
  }
  /** @param {number} dt */
  fixedUpdate(dt){
    const now=time.elapsed;
    if(now===this.lastTick || !(dt>0))return;
    this.lastTick=now;
    const wheel=this.entity.wheel;
    const s=wheel && wheel.enabled ? wheel.state : null;
    if(!wheel || !s || !s.available || !s.contact || s.initialOverlap || s.sleeping || !(s.normalForce>0)){
      this.body='';
      this.distance=0;
      return;
    }
    const last=this.previous;
    this.previous=s.center;
    if(this.body!==s.contactEntityId){
      this.body=s.contactEntityId;
      this.distance=0;
      return;
    }
    // Remove moving-ground velocity and suspension motion along the contact normal.
    const v=s.groundVelocity, n=s.normal;
    const x=s.center.x-last.x-v.x*dt, y=s.center.y-last.y-v.y*dt, z=s.center.z-last.z-v.z*dt;
    const normal=x*n.x+y*n.y+z*n.z;
    const travel=Math.sqrt(Math.max(0,x*x+y*y+z*z-normal*normal));
    const slip=Math.sqrt(s.longitudinalSlip*s.longitudinalSlip+s.lateralSlip*s.lateralSlip);
    const p=this.properties, skid=slip>=Math.max(0.25,p.skidSpeed);
    if(travel>150*dt || (!skid && travel<0.25*dt)){this.distance=0;return;}
    const spacing=Math.max(0.1,p.spacing);
    this.distance+=skid?slip*dt:travel;
    if(this.distance<spacing || now<this.nextCue)return;
    this.distance=0;

    const name=s.surface;
    const cue=name && name===p.firstSurface ? (skid?p.firstSkid:p.firstRoll) :
      name && name===p.secondSurface ? (skid?p.secondSkid:p.secondRoll) :
      (skid?p.defaultSkid:p.defaultRoll);
    if(!cue || !cue.valid || cue.id===this.entity.id || cue.id===s.contactEntityId ||
       cue.id===wheel.settings.chassisId)return;
    const audio=cue.audio, dust=cue.particles;
    if(!audio && !dust)return;
    this.nextCue=now+0.12;
    cue.transform={position:s.point};
    let burst=false, played=false;
    if(dust && dust.enabled && !dust.loop && !dust.localSpace && dust.burst===0)
      burst=cue.burst(skid?12:4);
    if(audio && audio.enabled && !audio.streamed && audio.ready){
      try {played=cue.playAudioOneShot();}
      catch(error){if(p.traceEffects)console.log(String(error));}
    }
    if(p.traceEffects)console.log('TYRE_EFFECT '+JSON.stringify({
      kind:skid?'skid':'roll',surface:name,body:s.contactEntityId,cue:cue.id,point:s.point,played,burst
    }));
  }
}
