import {world, input, ui, scenes, saves, console} from 'judas';

// The only physical operation by default is moving the gate. The optional
// pump takes only accepted downstream water and tracks the water in transit.
export default class {
 constructor(){
  this.state={ticks:0,open:false,pump:false,held:0,high:true};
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
  console.log('GATE_RESTORE '+JSON.stringify(this.state));
 }
 update(){
  if(input.pressed('view'))this.state.high=!this.state.high;
  if(input.pressed('beach'))scenes.load('Scenes/Beach.judas');
  if(input.pressed('wind'))scenes.load('Scenes/Wind.judas');
  if(input.pressed('surf'))scenes.load('Scenes/Surf.judas');
  if(input.pressed('planet'))scenes.load('Scenes/Planet.judas');
  if(input.pressed('reset'))scenes.reload();
  if(input.pressed('save'))this.request=saves.save('river-review');
  if(input.pressed('load'))this.request=saves.load('river-review');
 }
 camera(){
  world.setView(this.state.high?
    {position:{x:0,y:12.5,z:6},rotation:{w:.87036,x:-.49242,y:0,z:0}}:
    {position:{x:6.4,y:4.6,z:.6},rotation:{w:.67438,x:-.21263,y:.67438,z:.21263}},48);
 }
 presentationUpdate(){this.camera();}
 fixedUpdate(dt){
  const s=this.state,gate=world.entity('4'),grid=world.gridWaterRegions[0].gridWater;
  if(input.pressed('gate'))s.open=!s.open;
  if(input.pressed('pump'))s.pump=!s.pump;
  const pose=gate.transform,diff=(s.open?3.75:.95)-pose.position.y;
  if(Math.abs(diff)>.0001){
   const y=pose.position.y+Math.min(3*dt,Math.max(-3*dt,diff));
   gate.moveKinematic({position:{x:pose.position.x,y,z:pose.position.z},rotation:pose.rotation});
  }
  if(s.pump){
   const q=dt*.7;
   // The open circuit draws at the outlet. With the gate seated,
   // cycle through overlapping pickups across the bend as well. Their
   // upstream limit is x=-.60, downstream of the gate face (-.609).
   // Use one intake per step, always sharing the same tank and rate.
   const drain=Math.min(q,Math.max(0,1-s.held));
   if(drain>0){
    const port=!s.open && Math.abs(diff)<.0001?s.ticks%8:0;
    const point=port?{x:4.7,y:1.22,z:-3.75+.75*port}:{x:4.5,y:.36,z:.65};
    s.held-=grid.changeVolume(point,-drain,port?5.30:.85);
   }
   if(s.held>0)s.held-=grid.changeVolume({x:-4.4,y:1.57,z:-1.8},Math.min(q,s.held),.80);
  }
  if(s.ticks%20===0){
   const g=grid.state;
   const wet=(x,y,z)=>world.fluidSample({x,y,z},{x:0,y:1,z:0},.1,.14,{x:1,y:0,z:0}).immersion;
   console.log('GATE '+JSON.stringify([s.ticks,s.open,pose.position.y,s.pump,s.held,g.quantity,
    g.addedQuantity,g.removedQuantity,wet(-3,1.15,-1.8),wet(.55,.74,-.32),wet(4.5,.25,.65)]));
  }
  ++s.ticks;
 }
 uiUpdate(){
  if(!this.hud)return;
  const s=this.state,g=world.gridWaterRegions[0].gridWater.state;
  const gate=s.open?'Open':'Closed';
  this.hud.get('hud_title').text='2   River bend     /     '+gate+'     /     '+(s.pump?'Recirculating':'Gravity alone');
  this.hud.get('hud_help').text='G   Lift or lower gate     F   Return pump     V   View    R   Reset\nWater   '+g.quantity.toFixed(2)+' m3      In pump   '+s.held.toFixed(2)+' m3\n1 Beach   3 Wind   4 Surf   5 Planet   F6/F7 Save/load';
 }
}
