import {world, input, physics, ui, scenes, saves, console} from 'judas';

// The fixture generator inserts the same radial controls used by Harbour.
// harbour:math
const locations=[
 {title:'Harbour',at:'00 N    045 E',lat:0,lon:45,z:-16,goal:'Cross the bend. F sends a pulse through the centre pond.'},
 {title:'Highlands',at:'45 N    000 E',lat:45,lon:0,z:-20,goal:'Follow the road through the crossroads.'},
 {title:'Southern Coast',at:'30 S    180 E',lat:-30,lon:180,z:-17,goal:'Walk past the beacon. Hold Space to swim up.'}
];
const frame=i=>{
 const a=locations[i];
 const local=qm(axis(yAxis,a.lon*Math.PI/180),axis(xAxis,(90-a.lat)*Math.PI/180));
 const up0=rotate(local,yAxis),right0=rotate(local,xAxis),south=rotate(local,{x:0,y:0,z:1});
 return {local,up0,right0,south,centre:mul(up0,16384)};
};

export default class {
 constructor({entity}){
  this.entity=entity;
  this.state={tick:0,site:0,phase:3,destination:0,actor:'',yaw:Math.PI,pitch:-.18,overview:false};
 }
 start(){
  this.hud=ui.get('review');
  if(this.hud)this.hud.modal=false;
  this.wet=0;
  this.supported=false;
  this.request=0;
  this.loaded='';
  this.seen='';
  this.failure='';
  input.pointerCapture=!this.state.overview;
 }
 restore(){
  this.start();
  this.loaded='Restored';
  console.log('ATLAS_RESTORE '+JSON.stringify([this.state.tick,this.state.site,this.state.actor,world.origin]));
 }
 destroy(){input.pointerCapture=false;world.clearView();}
 update(){
  const s=this.state;
  if(input.pressed('reset'))scenes.reload();
  if(s.phase)return;
  if(input.pressed('view')){s.overview=!s.overview;input.pointerCapture=!s.overview;}
  if(!s.overview){
   s.yaw-=input.axis('look_x')*.0021;
   s.pitch=Math.max(-1.42,Math.min(1.42,s.pitch-input.axis('look_y')*.0021));
  }
  if(input.pressed('save')){this.loading=false;this.request=saves.save('atlas');}
  if(input.pressed('load')){this.loading=true;this.request=saves.load('atlas');}
  if(input.pressed('harbour'))s.destination=0;
  if(input.pressed('highlands'))s.destination=1;
  if(input.pressed('coast'))s.destination=2;
 }
 presentationUpdate(){
  const s=this.state;
  if(s.phase<3 && !s.actor)return;
  const {local,centre}=frame(s.site);
  if(s.overview || !s.actor){
   world.setView({position:world.toLocal(add(centre,rotate(local,{x:0,y:45,z:24}))),rotation:qm(local,face(0,-1.08))},64);
  }else{
   const explorer=world.entity(s.actor);
   world.setView({position:add(explorer.presentedTransform.position,mul(explorer.character.up,.62)),
                  rotation:qm(local,face(s.yaw,s.pitch))},70);
  }
 }
 fixedUpdate(dt){
  const s=this.state,planet=world.entity('3');
  const tick=s.tick++;
  if(!s.phase && s.destination!==s.site){
   // Ordinary game policy. Retire the player, wait for its query capsule,
   // then remove the old contact ring before changing charts.
   world.entity(s.actor).destroy();
   s.actor='';
   s.phase=1;
   this.failure='';
   this.wet=0;
   this.supported=false;
   this.request=0;
   this.loaded='';
   console.log('DEPART '+JSON.stringify([tick,s.site,s.destination]));
   return;
  }
  if(s.phase===1){
   planet.clearPlanetCollision();
   s.phase=2;
   try{world.requestOrigin(frame(s.destination).centre);}
   catch(e){s.destination=s.site;this.failure='Travel blocked. Clear active bodies before leaving.';console.log('ATLAS_BLOCK '+String(e));}
   return;
  }
  if(s.phase===2){
   const status=world.originState;
   if(status.pending){
    if(status.error){
     // A new body can still have vetoed the request at the fixed step.
     // Supersede the pending trip before using the departure site again.
     this.failure='Travel blocked. Clear active bodies before leaving.';
     console.log('ATLAS_BLOCK '+status.error);
     try{world.requestOrigin(world.origin);s.destination=s.site;}
     catch(e){console.log('ATLAS_BLOCK '+String(e));}
    }
    return;
   }
   s.site=s.destination;
   s.phase=3;
  }
  const {local,centre,up0,right0,south}=frame(s.site);
  if(s.phase===3){
   const ground=planet.planetSample(add(centre,mul(south,locations[s.site].z))).position;
   if(!planet.preparePlanetCollision(ground))return;
   const explorer=world.spawnPrefab('abc20000000000000000000000000001',
      {position:world.toLocal(add(ground,mul(up0,2.3))),rotation:local});
   s.actor=explorer.id;
   s.phase=0;
   s.yaw=Math.PI;
   s.pitch=s.site===2?-.10:-.18;
   console.log('ARRIVE '+JSON.stringify([tick,s.site,s.actor,world.origin,planet.planetState.colliders]));
   return;
  }
  const explorer=world.entity(s.actor),m=explorer.character,pose=explorer.transform,up=m.up;
  const ready=planet.preparePlanetCollision(world.toAbsolute(pose.position));
  if(!ready)return;
  // harbour:swim
  this.supported=state.supported;
  if(s.site===0 && input.pressed('pulse')){
   const pond=world.entity('100');
   const ok=!!pond?.gridWater && pond.gridWater.impulse(add(pond.transform.position,mul(up0,2.1)),mul(right0,3200),1.5);
   this.failure=ok?'':'Step near the active Advanced pond to send a pulse.';
   console.log('ATLAS_PULSE '+JSON.stringify([tick,ok]));
  }
  if(tick%30===0){
   const p=add(world.toAbsolute(pose.position),mul(centre,-1));
   const hit=physics.raycast(pose.position,mul(up,-1),9,{ignored:[explorer]});
   const g=world.entity('100')?.gridWater?.state,t=planet.planetState;
   const observer=world.entity(String([109,106,107][s.site]));
   const pad=observer && physics.raycast(add(observer.transform.position,mul(up0,3)),mul(up0,-1),5);
   console.log('ATLAS '+JSON.stringify([tick,s.site,dot(p,right0),dot(p,up0),dot(p,south),state.supported,this.wet,
     hit?Number(hit.entity.id):0,world.origin,g?.quantity,g?.storedDisplacement,g?.airMass,g?.simulationSuspended,
     t.colliders,pad?Number(pad.entity.id):0,s.actor,t.resident,t.leaves,t.triangles,g?.initialQuantity]));
  }
 }
 uiUpdate(){
  if(!this.hud)return;
  const s=this.state,a=locations[s.site];
  // Only the display waits for LOD. Neither gameplay nor saves depend
  // on rendering or presentation rate. A moving camera can change the
  // desired set every frame, so don't leave the user stuck in transit.
  if(s.phase || this.seen!==s.actor){
   this.seen=s.actor;
   this.initial=s.tick;
   this.settled=false;
  }else if(!this.settled && s.tick>this.initial+1){
   const p=world.entity('3').planetState;
   if(p.viewSettled || s.tick>this.initial+150){
    this.settled=true;
    if(!p.viewSettled)this.failure='Terrain still refining. You can continue.';
    console.log('ATLAS_VIEW '+JSON.stringify([s.tick,s.site,s.tick-this.initial,p.viewSettled,p.resident]));
   }
  }
  this.hud.get('transit').visible=!this.settled;
  this.hud.get('hud').visible=this.settled;
  if(!this.settled){
   const dest=locations[s.destination];
   this.hud.get('bearing').text='ATLAS     /     '+dest.at;
   this.hud.get('place').text=dest.title;
   this.hud.get('progress').text=this.failure||(s.phase?'Finding solid ground':'Preparing the local view');
   return;
  }
  const mode=this.wet>.5 && !this.supported?'Swimming':this.wet>.2?'Wading':'Explore';
  let notice=this.loaded;
  if(this.request){
   const result=saves.status(this.request);
   notice=result?.state==='completed'?(this.loading?'Restored':'Saved'):result?.state==='failed'?(this.loading?'Load failed':'Save failed'):'Working';
   if(result?.state==='failed' || result?.state==='completed'){
    this.loaded=notice;
    console.log('ATLAS_SLOT '+JSON.stringify([this.request,result.state,result.error]));
    this.request=0;
   }
  }
  this.hud.get('hud_title').text=a.title+'    /    '+mode+(notice?'    /    '+notice:'');
  this.hud.get('hud_help').text='1  Harbour     2  Highlands     3  Southern Coast\nWASD   Space / Q  Swim   V  View   F6 / F7  Save / Load\n'+(this.failure||a.goal);
 }
}
