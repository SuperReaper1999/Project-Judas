import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
const src=readFileSync(new URL('../docs/judasjs/examples/rain-wetness.js',import.meta.url),'utf8')
  .replace("import {weather, console} from 'judas';","export const weather={sample:()=>null};");
const {default:Rain,weather}=await import('data:text/javascript,'+encodeURIComponent(src));
const base={x:.8,y:.6,z:.4,a:.7};
let writes=0,clears=0;
const slot={state:{ready:true,status:'ready',model:'pbr',wetness:0,wetDarkening:.5,wetSmoothing:.75,
                   baseColor:base,roughness:.8},
            set(value){writes++;this.last=value;},clearOverrides(){clears++;}};
const entity={material:()=>slot,transform:{position:{x:1,y:2,z:3}}};
const properties={exposure:1,wetSeconds:2,drySeconds:4};
const rain=new Rain({entity,properties});
rain.fixedUpdate(.1);
assert.equal(writes+clears,0);
weather.sample=point=>{assert.equal(point,entity.transform.position);return {rain:.8};};
properties.exposure=.5;
for(let i=0;i<100;i++)rain.fixedUpdate(.1);
assert.equal(rain.state.amount,.4);
assert.equal(slot.last.baseColor.a,.7);
assert.ok(Math.abs(slot.last.baseColor.x-.64)<1e-8 && Math.abs(slot.last.roughness-.56)<1e-8);
const count=writes;
rain.fixedUpdate(.1);
assert.equal(writes,count);
weather.sample=()=>null;
rain.fixedUpdate(.4);
assert.ok(Math.abs(rain.state.amount-.3)<1e-8);
for(let i=0;i<20;i++)rain.fixedUpdate(.1);
assert.equal(clears,1);
properties.wetSeconds=-1;
properties.exposure=2;
weather.sample=()=>({rain:1});
rain.fixedUpdate(.05);
assert.equal(rain.state.amount,.5);
for(const patch of [{wetness:1},{model:'unlit'},{overridden:true},{status:'failed',ready:false}]) {
  const old=slot.state;
  slot.state={...old,...patch};
  const other=new Rain({entity,properties});
  other.fixedUpdate(1);
  assert.equal(other.state.disabled,true);
  slot.state=old;
}
console.log('Rain exposure, saturation, fallback, bounds and manual mode PASS');
