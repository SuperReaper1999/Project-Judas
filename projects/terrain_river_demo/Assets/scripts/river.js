import {input,world,saves,ui} from 'judas';
export const properties={enabled:{type:'boolean',default:true}};
export default class {
 constructor({entity,properties}){this.entity=entity;this.state={running:properties.enabled,held:.25,steps:0};}
 camera(){world.setView({position:{x:0,y:6,z:9},rotation:{w:0.970137,x:-0.242566,y:0,z:0}},48);}
 start(){this.hud=ui.get('river_hud');if(this.hud)this.hud.modal=false;this.camera();}
 restore(){this.start();console.log('RIVER_RESTORED '+JSON.stringify({state:this.state,water:this.entity.gridWater.state}));}
 presentationUpdate(){this.camera();}
 uiUpdate(){if(!this.hud)return;const s=this.entity.gridWater.state;
  this.hud.get('hud_title').text='FINITE RIVER WATCH / FLOW '+(this.state.running?'ON':'OFF');
  this.hud.get('hud_status').text='IN +'+s.addedQuantity.toFixed(2)+'  OUT -'+s.removedQuantity.toFixed(2)+'  HELD '+this.state.held.toFixed(2)+' m3';}
 update(){if(input.pressed('save'))this.request=saves.save('terrain-river');
  if(input.pressed('load'))this.request=saves.load('terrain-river');}
 fixedUpdate(dt){const w=this.entity.gridWater;if(input.pressed('flow'))this.state.running=!this.state.running;
  if(this.state.running){const quota=.3*dt;
   const removed=-w.changeVolume({x:3.6,y:.6,z:0},-Math.min(quota,Math.max(0,.5-this.state.held)),.7);
   this.state.held+=removed;
   const added=w.changeVolume({x:-3.6,y:1.35,z:0},Math.min(this.state.held,quota),.7);
   this.state.held-=added;
  }
  this.state.steps++;
 }
}
