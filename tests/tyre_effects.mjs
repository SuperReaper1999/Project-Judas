// Replay contact edge cases against the exact script copied into a game.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
const text=readFileSync(new URL('../docs/judasjs/examples/tyre-effects.js',import.meta.url),'utf8');
const source=text.replace("import {console, time} from 'judas';",'export const time={elapsed:0};');
const {default:Effects,properties,time}=await import('data:text/javascript,'+encodeURIComponent(source));
const zero={x:0,y:0,z:0};
const state={available:true,contact:true,normal:{x:0,y:1,z:0},contactEntityId:'2',surface:'gravel',
  center:zero,point:zero,groundVelocity:zero,normalForce:0,longitudinalSlip:-26,lateralSlip:0};
const wheel={enabled:true,state,settings:{chassisId:'100'}};
const bursts=[];
const emitter={valid:true,id:'8',particles:{enabled:true,burst:0},
  burst(n){bursts.push(n);return true;}};
const settings=Object.fromEntries(Object.entries(properties).map(([k,v])=>[k,v.default]));
Object.assign(settings,{spacing:.2,secondSkid:emitter,secondRoll:emitter});
const script=new Effects({entity:{id:'101',wheel},properties:settings});
function step(n=1){
  for(let i=0;i<n;i++){time.elapsed+=.02;script.fixedUpdate(.02);}
}
step(20); // spinning under zero load
state.normalForce=550;
for(const flag of ['initialOverlap','sleeping']){
  state[flag]=true;
  step(20);
  state[flag]=false;
}
state.contact=false;
step(20);
state.contact=true;
wheel.enabled=false;
step(20);
wheel.enabled=true;
state.longitudinalSlip=0;
step(20); // stopped
state.groundVelocity={x:15,y:0,z:0};
for(let i=1;i<=20;i++){state.center={x:.3*i,y:0,z:0};step();}
assert.deepEqual(bursts,[]);
state.groundVelocity=zero;
state.lateralSlip=15;
script.restore();
step();
assert.deepEqual(bursts,[]);
step();
script.fixedUpdate(.02);
step(4);
assert.deepEqual(bursts,[12]);
state.surface=null;
step(15);
assert.deepEqual(bursts,[12]);
settings.defaultSkid=emitter;
step();
assert.deepEqual(bursts,[12,12]);
console.log('PASS no-load spin, overlap, sleep, lift, disabled, idle, platform, restore, lateral slip, rate limit and fallback');
