import {world, input, ui, scenes, saves, console} from 'judas';

export default class {
 constructor({entity}){
  this.entity=entity;
  this.state={ticks:0,phase:0,active:false,repeat:false,view:0};
 }
 start(){
  this.hud=ui.get('review');
  if(this.hud)this.hud.modal=false;
  input.pointerCapture=false;
  this.camera();
 }
 destroy(){world.clearView();}
 restore(){
  this.start();
  console.log('SURF_RESTORE '+JSON.stringify(this.state));
 }
 update(){
  if(input.pressed('view'))this.state.view=(this.state.view+1)%3;
  if(input.pressed('beach'))scenes.load('Scenes/Beach.judas');
  if(input.pressed('river'))scenes.load('Scenes/River.judas');
  if(input.pressed('wind'))scenes.load('Scenes/Wind.judas');
  if(input.pressed('planet'))scenes.load('Scenes/Planet.judas');
  if(input.pressed('reset'))scenes.reload();
  if(input.pressed('save'))this.request=saves.save('surf-review');
  if(input.pressed('load'))this.request=saves.load('surf-review');
 }
 camera(){
  const v=this.state.view;
  const pose=v===0?{position:{x:0,y:7.8,z:6},rotation:{w:.921061,x:-.389418,y:0,z:0}}:
    v===1?{position:{x:4.9,y:2.26,z:.9},rotation:{w:.75261,x:-.08693,y:.64796,z:.07484}}:
    {position:{x:-.2,y:2.44,z:4},rotation:{w:.99452,x:-.10453,y:0,z:0}};
  world.setView(pose,46);
 }
 presentationUpdate(){this.camera();}
 fixedUpdate(dt){
  const s=this.state,grid=world.gridWaterRegions[0].gridWater;
  if(input.pressed('pump'))s.repeat=!s.repeat;
  if(s.repeat||input.pressed('jump'))s.active=true;
  if(s.active){
   const period=2.4;
   for(const z of [-1.5,-.5,.5,1.5])
    grid.driveWave({x:-5.15,y:.91,z},{x:14500,y:0,z:0},period,s.phase,dt,.86);
   s.phase+=dt/period;
   if(s.phase>=1){
    s.phase-=1;
    s.active=s.repeat;
    if(!s.active)s.phase=0;
   }
  }
  if(s.ticks%15===0){
   const g=grid.state;
   const wet=(x,y)=>world.fluidSample({x,y,z:-.5},{x:0,y:1,z:0},.08,.12,{x:1,y:0,z:0});
   console.log('SURF '+JSON.stringify([s.ticks,s.active,s.phase,this.entity.transform.position,
     wet(-2,1.39).velocity.x,wet(1,1.39).velocity.x,wet(3.25,1.65).immersion,
     g.quantity,g.addedQuantity,g.removedQuantity,wet(3.75,1.75).immersion]));
  }
  ++s.ticks;
 }
 uiUpdate(){
  if(!this.hud)return;
  const s=this.state;
  this.hud.get('hud_title').text='4   Surf    /    '+(s.repeat?'Wave train':s.active?'Single pulse':'Paddle off');
  this.hud.get('hud_help').text='Space   One wave     F   Continuous     V   View\nR   Reset     F6 / F7   Save or load\n1 Beach     2 River     3 Wind     5 Planet';
 }
}
