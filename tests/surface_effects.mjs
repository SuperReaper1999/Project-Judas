// Deterministic negative controls for the same game template the desktop test exports.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
const text=readFileSync(new URL('../docs/judasjs/examples/surface-effects.js',import.meta.url),'utf8');
const source=text.replace("import {physics, console, time} from 'judas';",
  'export const time={elapsed:0}, physics={};');
const {default:Effects,properties,physics,time}=await import('data:text/javascript,'+encodeURIComponent(source));
const zero={x:0,y:0,z:0}, up={x:0,y:1,z:0};
const state={supported:true,up,supportNormal:up,supportEntityId:'2',
  actualDisplacement:zero,supportVelocity:zero,velocity:zero};
const player={id:'1',character:{state},transform:{position:up}};
let shots=0, dust=0;
const emitter={valid:true,id:'8',audio:{ready:true,enabled:true},
  particles:{enabled:true,burst:0},playAudioOneShot(){shots++;return true;},
  burst(n){dust+=n;return true;}};
const settings=Object.fromEntries(Object.entries(properties).map(([k,v])=>[k,v.default]));
Object.assign(settings,{stride:.2,firstStep:emitter,firstLanding:emitter});
const script=new Effects({entity:player,properties:settings});
const hit={entityId:'2',normal:up,surface:'wood',point:zero};
physics.raycast=()=>hit;
function step(n=1){
  for(let i=0;i<n;i++){time.elapsed+=.02;script.fixedUpdate(.02);}
}
step(20);
state.actualDisplacement={x:.21,y:0,z:0};
state.supportVelocity={x:10.5,y:0,z:0};
step(10); // carried by a platform
state.supportVelocity=zero;
hit.entityId='9';
step(5); // another body under the centre ray
hit.entityId='2';
state.supported=false;
state.velocity={x:0,y:-4,z:0};
step(12);
script.restore();
state.supported=true;
step();
assert.equal(shots,0);
assert.equal(dust,0);
step();
script.fixedUpdate(.02); // duplicate same simulation tick
assert.deepEqual([shots,dust],[1,8]);
hit.surface=null;
step(5);
assert.equal(shots,1);
settings.defaultStep=emitter;
step();
assert.deepEqual([shots,dust],[2,16]);
assert.deepEqual(emitter.transform.position,zero);
console.log('PASS idle, platform, support mismatch, airborne restore, duplicate tick, fallback');
