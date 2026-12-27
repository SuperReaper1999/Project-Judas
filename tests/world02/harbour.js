import {world, input, physics, ui, scenes, saves, console} from 'judas';

// The workshop's radial motor and Water Review's buoyancy recipe. The fixture
// only owns input, camera and observations. All four features come from Scene.
const add=(a,b)=>({x:a.x+b.x,y:a.y+b.y,z:a.z+b.z});
const mul=(a,s)=>({x:a.x*s,y:a.y*s,z:a.z*s});
const dot=(a,b)=>a.x*b.x+a.y*b.y+a.z*b.z;
const length=a=>Math.sqrt(dot(a,a));
const norm=a=>length(a)>1e-6?mul(a,1/length(a)):{x:0,y:0,z:0};
const tangent=(a,u)=>add(a,mul(u,-dot(a,u)));
const qm=(a,b)=>({w:a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z,x:a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y,y:a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,z:a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w});
const axis=(a,t)=>({w:Math.cos(t/2),...mul(a,Math.sin(t/2))});
const rotate=(q,v)=>{const r=qm(qm(q,{w:0,...v}),{w:q.w,x:-q.x,y:-q.y,z:-q.z});return {x:r.x,y:r.y,z:r.z}};
const xAxis={x:1,y:0,z:0},yAxis={x:0,y:1,z:0};
const face=(yaw,pitch)=>qm(axis(yAxis,yaw),axis(xAxis,pitch));
const corner=false;
const local=qm(axis(yAxis,Math.PI/4),axis(xAxis,corner?Math.acos(1/Math.sqrt(3)):Math.PI/2));
const up0=rotate(local,yAxis),right0=rotate(local,xAxis),south=rotate(local,{x:0,y:0,z:1});
const centre=mul(up0,16384);

export default class {
 constructor({entity}){
  this.entity=entity;
  this.state={tick:0,yaw:Math.PI,pitch:-.22,overview:false};
 }
 start(){
  this.hud=ui.get('review');
  this.wet=0;
  if(this.hud)this.hud.modal=false;
  input.pointerCapture=!this.state.overview;
  this.camera(this.entity.transform);
  this.prepare();
 }
 restore(){
  this.start();
  console.log('HARBOUR_RESTORE '+JSON.stringify([this.state.tick,world.origin]));
 }
 prepare(){this.ready=world.entity('3').preparePlanetCollision(world.toAbsolute(this.entity.transform.position));}
 destroy(){input.pointerCapture=false;world.clearView();}
 update(){
  const s=this.state;
  if(input.pressed('view')){s.overview=!s.overview;input.pointerCapture=!s.overview;}
  if(!s.overview){
   s.yaw-=input.axis('look_x')*.0021;
   s.pitch=Math.max(-1.42,Math.min(1.42,s.pitch-input.axis('look_y')*.0021));
  }
  if(input.pressed('reset'))scenes.reload();
  if(input.pressed('origin_shift'))world.requestOrigin(world.toAbsolute(this.entity.transform.position));
  if(input.pressed('save'))this.request=saves.save('harbour');
  if(input.pressed('load'))this.request=saves.load('harbour');
  this.prepare();
 }
 camera(pose){
  const s=this.state;
  if(s.overview)world.setView({position:world.toLocal(add(centre,rotate(local,{x:0,y:48,z:27}))),rotation:qm(local,face(0,-1.09))},63);
  else world.setView({position:add(pose.position,mul(this.entity.character.up,.62)),
                      rotation:qm(local,face(s.yaw,s.pitch))},70);
 }
 presentationUpdate(){this.camera(this.entity.presentedTransform);}
 fixedUpdate(dt){
  const s=this.state,m=this.entity.character,up=m.up,pose=this.entity.transform;
  const h=qm(local,axis(yAxis,s.yaw));
  const forward=norm(tangent(rotate(h,{x:0,y:0,z:-1}),up)),right=norm(tangent(rotate(h,xAxis),up));
  let dir=add(mul(forward,input.axis('move_y')),mul(right,input.axis('move_x')));
  if(length(dir)>1)dir=norm(dir);
  const state=m.state,water=world.fluidSample(pose.position,up,.6,.3,right);
  this.wet=water.immersion;
  let v=m.velocity;
  if(state.supported){
   const support=state.supportVelocity,own=tangent(add(v,mul(support,-1)),up);
   const change=add(mul(dir,3.1),mul(own,-1));
   v=add(support,add(own,mul(norm(change),Math.min(length(change),24*dt))));
   if(input.pressed('jump')&&this.wet<.3)v=add(v,mul(up,4.3));
  }else if(length(dir)>0){
   const speed=dot(tangent(v,up),norm(dir));
   if(speed<3.1)v=add(v,mul(norm(dir),Math.min(8*dt,3.1-speed)));
  }
  if(this.wet>0){
   const lift=mul(add(m.gravity,mul(water.acceleration,-1)),-water.density/930*this.wet);
   const swim=add(dir,mul(up,(input.held('jump')?1:0)-(input.held('dive')?1:0)));
   v=add(water.velocity,mul(add(v,mul(water.velocity,-1)),Math.exp(-2*this.wet*dt)));
   m.accelerate(add(lift,mul(norm(swim),7*this.wet)));
  }
  m.velocity=v;
  if(s.tick%30===0){
   const p=add(world.toAbsolute(pose.position),mul(centre,-1));
   const hit=physics.raycast(pose.position,mul(up,-1),8,{ignored:[this.entity]});
   const row=[s.tick,dot(p,right0),dot(p,up0),dot(p,south),state.supported,this.wet,hit?Number(hit.entity.id):0,world.origin,this.ready];
   console.log('HARBOUR '+JSON.stringify(row));
  }
  s.tick++;
 }
 uiUpdate(){
  if(!this.hud)return;
  const moving=this.entity.character.state.supported;
  const mode=this.wet>.2?(moving?'Wading':'Swimming'):(moving?'On ground':'In air');
  this.hud.get('hud_title').text=(corner?'Three faces':'Harbour')+'    /    '+mode+'    /    '+Math.round(this.wet*100)+'% submerged';
  this.hud.get('hud_help').text='WASD   Walk     Space   Up     Q   Dive     V   View\nO   Shift origin      R   Restart      F6 / F7   Save or load\n'+(corner?'Cross the painted ridge and try the overhead view.':'Cross the road and swim to the far bank.');
 }
}
