import {world, weather, input, ui, scenes, saves, console} from 'judas';

// Two identical basins with opposite windbreaks. Only the weather changes.
// Buoys have no weather response or script forces of their own.
export default class {
 constructor({entity}){
  this.entity=entity;
  this.state={ticks:0,direction:0,gust:true,overview:true};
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
  console.log('WIND_RESTORE '+JSON.stringify(this.state));
 }
 camera(){
  world.setView(this.state.overview?
    {position:{x:0,y:10.8,z:8.3},rotation:{w:.89687,x:-.44229,y:0,z:0}}:
    {position:{x:0,y:3.3,z:9.5},rotation:{w:.99254,x:-.12187,y:0,z:0}},51);
 }
 presentationUpdate(){this.camera();}
 update(){
  if(input.pressed('view'))this.state.overview=!this.state.overview;
  if(input.pressed('beach'))scenes.load('Scenes/Beach.judas');
  if(input.pressed('river'))scenes.load('Scenes/River.judas');
  if(input.pressed('surf'))scenes.load('Scenes/Surf.judas');
  if(input.pressed('planet'))scenes.load('Scenes/Planet.judas');
  if(input.pressed('reset'))scenes.reload();
  if(input.pressed('save'))this.request=saves.save('wind-review');
  if(input.pressed('load'))this.request=saves.load('wind-review');
 }
 flow(z){
  return world.fluidSample({x:1,y:1.04,z},{x:0,y:1,z:0},.07,.14,{x:1,y:0,z:0}).velocity.x;
 }
 fixedUpdate(){
  const s=this.state,axis=input.axis('move_x');
  const direction=input.pressed('jump')?0:axis<-.5?-1:axis>.5?1:s.direction;
  const change=input.pressed('gate');
  if(change || direction!==s.direction){
   if(change)s.gust=!s.gust;
   s.direction=direction;
   this.entity.weather.transition({wind:{x:direction*24,y:0,z:0},gust:direction&&s.gust?9:0},1.5);
  }
  if(s.ticks%20===0){
   const q=weather.sample({x:0,y:1.2,z:0});
   const rows=['3','4'].map(id=>world.entity(id).gridWater.state);
   console.log('WIND '+JSON.stringify([s.ticks,s.direction,s.gust,q?.wind.x??0,
     this.flow(-1.85),this.flow(1.85),world.entity('5').transform.position,world.entity('6').transform.position,
     ...rows.map(g=>[g.quantity,g.addedQuantity,g.removedQuantity])]));
  }
  ++s.ticks;
 }
 uiUpdate(){
  if(!this.hud)return;
  const air=weather.sample({x:0,y:1.2,z:0});
  const speed=air?.wind.x??0;
  const title=Math.abs(speed)<.01?'Calm':(speed<0?'Left   ':'Right   ')+Math.abs(speed).toFixed(1)+' m/s';
  this.hud.get('hud_title').text='3   Windbreaks  /  '+title+'  /  '+(this.state.gust?'Gusts on':'Steady');
  const drift=id=>(100*world.entity(id).transform.position.x).toFixed(0)+' cm';
  this.hud.get('hud_help').text='A / D   Wind left / right     Space   Calm     G   Gusts\nFloat travel   Orange '+drift('5')+'     Yellow '+drift('6')+'     V   View\n1 Beach  2 River  4 Surf  5 Planet  R Reset  F6/F7 Save/load';
 }
}
