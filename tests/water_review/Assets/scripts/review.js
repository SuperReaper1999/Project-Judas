import {world, input, ui, scenes, saves, console} from 'judas';

// The same capsule and water sample as Water V2 Workshop. No forced swim
// mode, waterline test, position correction or automatic tide cycle.
const add=(a,b)=>({x:a.x+b.x,y:a.y+b.y,z:a.z+b.z});
const mul=(a,s)=>({x:a.x*s,y:a.y*s,z:a.z*s});
const dot=(a,b)=>a.x*b.x+a.y*b.y+a.z*b.z;
const length=a=>Math.sqrt(dot(a,a));
const norm=a=>length(a)>1e-6?mul(a,1/length(a)):{x:0,y:0,z:0};
const tangent=(a,u)=>add(a,mul(u,-dot(a,u)));
const qm=(a,b)=>({w:a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z,x:a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y,y:a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,z:a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w});
const axis=(a,t)=>({w:Math.cos(t/2),...mul(a,Math.sin(t/2))});
const rotate=(q,v)=>{const r=qm(qm(q,{w:0,...v}),{w:q.w,x:-q.x,y:-q.y,z:-q.z});return {x:r.x,y:r.y,z:r.z}};
const xAxis={x:1,y:0,z:0}, yAxis={x:0,y:1,z:0};
const face=(yaw,pitch)=>qm(axis(yAxis,yaw),axis(xAxis,pitch));

export const properties={planet:{type:'boolean',default:false}};
export default class {
 constructor({entity,properties}){
  this.entity=entity;
  this.planet=properties.planet;
  this.state={tick:0,yaw:this.planet?1.43:Math.PI/2,pitch:-.36,overview:false,tide:'Normal'};
 }
 start(){
  this.hud=ui.get('review');
  this.wet=0;
  if(this.hud)this.hud.modal=false;
  input.pointerCapture=!this.state.overview;
  this.camera(this.entity.transform);
 }
 restore(){
  this.start();
  console.log((this.planet?'PLANET_RESTORE ':'REVIEW_RESTORE ')+JSON.stringify(this.state));
 }
 destroy(){input.pointerCapture=false;world.clearView();}
 update(){
  const s=this.state;
  if(input.pressed('view')){s.overview=!s.overview;input.pointerCapture=!s.overview;}
  if(!s.overview){
   s.yaw-=input.axis('look_x')*.0021;
   s.pitch=Math.max(-1.42,Math.min(1.42,s.pitch-input.axis('look_y')*.0021));
  }
  if(input.pressed('river'))scenes.load('Scenes/River.judas');
  if(input.pressed('beach'))scenes.load('Scenes/Beach.judas');
  if(input.pressed('wind'))scenes.load('Scenes/Wind.judas');
  if(input.pressed('surf'))scenes.load('Scenes/Surf.judas');
  if(input.pressed('planet'))scenes.load('Scenes/Planet.judas');
  if(input.pressed('reset'))scenes.reload();
  const slot=this.planet?'planet-review':'water-review';
  if(input.pressed('save'))this.request=saves.save(slot);
  if(input.pressed('load'))this.request=saves.load(slot);
  if(this.planet)world.entity('1').preparePlanetCollision(world.toAbsolute(this.entity.transform.position));
 }
 camera(pose){
  const s=this.state;
  if(s.overview)world.setView({position:{x:0,y:17,z:7},rotation:face(0,-1.12)},56);
  else world.setView({position:add(pose.position,mul(this.entity.character.up,.62)),
                      rotation:qm(pose.rotation,face(s.yaw,s.pitch))},70);
 }
 presentationUpdate(){this.camera(this.entity.presentedTransform);}
 fixedUpdate(dt){
  const s=this.state,m=this.entity.character,up=m.up,pose=this.entity.transform;
  const domains=world.gridWaterRegions,grid=domains.length?domains[0].gridWater:null;
  if(this.planet){
   if(grid && input.pressed('pump'))grid.impulse({x:-1,y:-.34,z:1.5},{x:1850,y:1350,z:0},.68);
  }else if(grid){
   if(input.pressed('high')&&grid.setSeaLevel(2.72))s.tide='High tide';
   if(input.pressed('low')&&grid.setSeaLevel(1.4))s.tide='Low tide';
  }
  const h=qm(pose.rotation,axis(yAxis,s.yaw));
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
  if(grid && s.tick%(this.planet?15:30)===0){
   const g=grid.state,b=world.entity('4').transform.position;
   const row=[s.tick,pose.position,state.supported,this.wet,b,g.quantity,g.addedQuantity,g.removedQuantity];
   if(this.planet){
    const sample=world.fluidSample({x:-1,y:-.35,z:1.5},yAxis,.1,.05,xAxis);
    console.log('PLANET '+JSON.stringify([...row,m.gravity,sample.velocity.x,sample.immersion]));
   }else console.log('BEACH '+JSON.stringify([...row,s.tide]));
  }
  ++s.tick;
 }
 uiUpdate(){
  if(!this.hud)return;
  const s=this.state,m=this.entity.character.state;
  const motion=m.supported?(this.wet>.01?'Wading':'On sand'):(this.wet>.1?'Swimming':'Airborne');
  if(this.planet){
   const advanced=world.gridWaterRegions.length>0;
   this.hud.get('hud_title').text='5   Polar lake    /    '+motion+'   '+Math.round(this.wet*100)+'%';
   this.hud.get('hud_help').text='WASD   Move     Space   Up     Q   Dive     V   View\n'+(advanced?'F   Send wave':'Basic water')+'     R   Reset     F6 / F7   Save or load\n1 Beach     2 River     3 Wind     4 Surf';
   return;
  }
  this.hud.get('hud_title').text='1   Tidal pool     /     '+motion+'   '+Math.round(this.wet*100)+'%    /    '+s.tide;
  this.hud.get('hud_help').text='WASD   Move      Space   Up      Q   Dive      V   View\nH / L   High or low tide      R   Reset      F6 / F7   Save or load\n2 River gate     3 Wind     4 Surf     5 Planet';
 }
}
