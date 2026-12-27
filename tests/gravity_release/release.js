import {world,physics,console,ui,saves,input} from 'judas';

// Read-only watch controller. The authored initial-fill outline supplies all
// water. There are no runtime water sources, impulses or prescribed currents.
export const properties={enabled:{type:'boolean',default:false}};
export default class {
 constructor({entity}){this.entity=entity;this.state={tick:0,initial:null,air:null};}
 start(){this.hud=ui.get('river_hud');if(this.hud)this.hud.modal=false;}
 restore(){this.start();console.log('RESTORE '+JSON.stringify([this.state.tick,this.entity.gridWater.state]));}
 presentationUpdate(){world.setView({position:{x:0,y:6,z:9},rotation:{w:.970137,x:-.242566,y:0,z:0}},48);}
 uiUpdate(){if(!this.hud)return;const s=this.entity.gridWater.state;
  this.hud.get('hud_title').text='FINITE DOWNHILL RELEASE / WATCH';
  this.hud.get('hud_help').text='Initial upstream water only. Gravity moves it downhill.\nRed marker    F6 save    F7 load';
  this.hud.get('hud_status').text='Water '+s.quantity.toFixed(2)+' m3  In +'+s.addedQuantity.toFixed(2)+'  Out -'+s.removedQuantity.toFixed(2);
  this.hud.get('hud_edit').text='Upright grid / physical terrain / no pump';}
 update(){if(input.pressed('save'))this.request=saves.save('downhill-release');if(input.pressed('load'))this.request=saves.load('downhill-release');}
 fixedUpdate(){const t=this.state.tick++,g=this.entity.gridWater,s=g.state,b=world.entity('4');
  if(this.state.initial===null){this.state.initial=s.quantity;this.state.air=s.airMass;}
  if(s.paused||s.error||Math.abs(s.quantity-this.state.initial)>1e-6||
     Math.abs(s.airMass-this.state.air)>1e-5||s.addedQuantity!==0||s.removedQuantity!==0)
   throw Error('finite water/air ledger or solver failure');
  if(t===0){const height=x=>physics.raycast({x,y:3,z:.8},{x:0,y:-1,z:0},6).point.y;
   console.log('GRADE '+JSON.stringify([height(-3),height(-1),height(1),height(3)]));}
  if(t%10===0||(t>=95&&t<=151)){const up={x:0,y:1,z:0},side={x:1,y:0,z:0};
   const sample=x=>world.fluidSample({x,y:.55-.1*x,z:.8},up,.06,.1,side);
   const position=b.transform.position,bodyWater=world.fluidSample(position,up,.2,.2,side);
   console.log('RELEASE '+JSON.stringify([t,s.quantity,s.airMass,s.addedQuantity,s.removedQuantity,
     position,b.velocity,b.angularVelocity,[-3,-1,0,1,2,3].map(sample),bodyWater]));}
 }
}
