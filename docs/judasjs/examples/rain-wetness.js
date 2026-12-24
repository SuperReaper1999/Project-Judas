// Owns colour and roughness of dry PBR slot 0. Use one writer per slot.
import {weather, physics, console} from 'judas';

export const properties = {
  exposure: {type:'number',default:1},
  wetSeconds: {type:'number',default:2},
  drySeconds: {type:'number',default:4},
  automaticCover: {type:'boolean',default:false},
  drainSeconds: {type:'number',default:0}
};

/** @param {number} value */
function unit(value) { return Math.max(0,Math.min(1,value)); }
/** @param {number} value */
function seconds(value) { return Math.max(0.1,Math.min(3600,value)); }

export default class {
  /** @param {import('judas').ScriptContext<{exposure:number,wetSeconds:number,drySeconds:number,automaticCover:boolean,drainSeconds:number}>} context */
  constructor({entity,properties}) {
    this.entity=entity;
    this.properties=properties;
    this.state={initialized:false,disabled:false,amount:0,covered:false,coverWait:0,r:0,g:0,b:0,a:1,rough:0,darken:0,smooth:0};
    this.refresh=false;
  }
  restore() {
    if(typeof this.state.coverWait!=='number'){
      this.state.coverWait=0;
      this.state.covered=false;
    }
    this.refresh=this.state.amount>0;
  }
  /** @param {number} dt */
  fixedUpdate(dt) {
    const s=this.state;
    if(s.disabled || !(dt>0))return;
    if(!s.initialized) {
      const m=this.entity.material(0).state;
      if(m.status==='pending')return;
      if(!m.ready || m.model!=='pbr' || m.wetness!==0 || m.overridden) {
        console.log('Rain wetness needs an available dry PBR material on slot 0 without runtime overrides.');
        s.disabled=true;
        return;
      }
      s.r=m.baseColor.x;s.g=m.baseColor.y;s.b=m.baseColor.z;s.a=m.baseColor.a;
      s.rough=m.roughness;s.darken=m.wetDarkening;s.smooth=m.wetSmoothing;
      s.initialized=true;
    }
    const p=this.properties;
    const exposure=unit(p.exposure);
    const field=exposure>0 ? weather.sample(this.entity.transform.position) : null;
    let target=field ? unit(field.rain)*exposure : 0;
    if(p.automaticCover && field && target>0) {
      s.coverWait-=dt;
      if(s.coverWait<=0.000001) {
        // The camera's visual shelter grid may be nowhere near this object.
        s.covered=physics.raycast(this.entity.transform.position,field.up,80,
                                 {ignored:[this.entity],includeSensors:false})!==null;
        s.coverWait=.2;
      }
      if(s.covered)target=0;
    } else {
      s.covered=false;
      s.coverWait=0;
    }
    // Optional faster loss of the top half of the film. Never drain through
    // the rain equilibrium or remove the retained half with this extra rate.
    const drain=p.drainSeconds>0 ? Math.min(Math.max(0,s.amount-.5),.5*dt/seconds(p.drainSeconds)) : 0;
    const next=target>s.amount ? Math.min(target,s.amount+dt/seconds(p.wetSeconds))
                               : Math.max(target,s.amount-dt/seconds(p.drySeconds)-drain);
    if(next===s.amount && !this.refresh)return;
    const slot=this.entity.material(0);
    if(next===0)slot.clearOverrides();
    else {
      const f=1-next*s.darken;
      slot.set({baseColor:{x:s.r*f,y:s.g*f,z:s.b*f,a:s.a},roughness:s.rough*(1-next*s.smooth)});
    }
    s.amount=next;
    this.refresh=false;
  }
}
