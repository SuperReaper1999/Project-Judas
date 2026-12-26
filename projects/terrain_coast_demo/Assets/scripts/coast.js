import {input,world,saves,ui} from 'judas';
export default class {
 constructor({entity}){this.entity=entity;this.state={phase:0,wave:true};}
 camera(){world.setView({position:{x:-6.5,y:3.4,z:6.5},rotation:{w:0.913506,x:-0.138069,y:-0.378388,z:-0.057181}},50);}
 start(){this.hud=ui.get('coast_hud');if(this.hud)this.hud.modal=false;this.camera();}
 restore(){this.start();console.log('TERRAIN_COAST_RESTORED '+JSON.stringify({phase:this.state.phase,wave:this.state.wave,water:this.entity.gridWater.state}));}
 presentationUpdate(){this.camera();}
 uiUpdate(){if(!this.hud)return;const water=this.entity.gridWater,level=water.state;
  this.hud.get('hud_title').text='COAST WATCH / '+(level.seaLevelControlled?(level.seaLevel>.8?'HIGH':'LOW'):'INITIAL')+' / WAVES '+(this.state.wave?'ON':'OFF');}
 update(){if(input.pressed('save'))this.request=saves.save('terrain-coast');
  if(input.pressed('load'))this.request=saves.load('terrain-coast');}
 fixedUpdate(dt){const water=this.entity.gridWater;
  if(input.pressed('high')&&!water.setSeaLevel(1.1))throw Error('high sea level rejected');
  if(input.pressed('low')&&!water.setSeaLevel(.45))throw Error('low sea level rejected');
  if(input.pressed('wave'))this.state.wave=!this.state.wave;
  if(this.state.wave)water.driveWave({x:-2.2,y:.5,z:0},{x:5000,y:0,z:0},1,this.state.phase,dt,.65);
  this.state.phase=(this.state.phase+dt)%1;
 }
}
