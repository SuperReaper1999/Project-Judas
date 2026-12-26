import {input,world,saves} from 'judas';
export default class {
 constructor({entity}){this.entity=entity;this.state={phase:0,wave:true};}
 camera(){world.setView({position:{x:0,y:4.2,z:8},rotation:{w:0.976976,x:-0.213350,y:0,z:0}},55);}
 start(){this.camera();}
 restore(){this.camera();console.log('TERRAIN_COAST_RESTORED '+JSON.stringify({phase:this.state.phase,wave:this.state.wave,water:this.entity.gridWater.state}));}
 presentationUpdate(){this.camera();}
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
