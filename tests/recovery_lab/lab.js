import {world,input,console,physics} from 'judas';
export const properties={};
function chain(side){
 return {upper:'Thigh'+side,lower:'Shin'+side,foot:'Sole'+side,contactOffset:[0,-.041,0],
  halfExtents:[.069,.042,.155],patches:[{offset:[0,-.041,0],normal:[0,-1,0],radius:.18}]};
}
function region(id,joints,stiffness,damping,maxTorque,effortWeight=1){
 return {id,joints,stiffness,damping,maxTorque,effortWeight};
}
export default class Recovery {
 constructor({entity}){this.actor=entity;this.tick=0;this.stable=0;this.state={};}
 presentationUpdate(){
  world.setView({position:this.supine ? {x:3.12,y:1.38,z:-2.08} : {x:2.43,y:1.25,z:-1.12},rotation:{x:-.048,y:.839,z:.075,w:.537}});
 }
 fixedUpdate(dt){
  const e=this.actor,a=e.animation,r=e.ragdoll;
  if(!a.info.ready)return;
  const k=this.tick++;
  if(k===0){
   const effort=input.held('run') ? .08 : input.held('jump') ? .5 : 1;
   console.log('effort '+effort);
   r.configurePhysical({solverDrives:true,regions:[
    region('palms',['PalmA','PalmB','Cranial'],1250,40,100),
    region('left',['ShoulderA'],4200,160,310,effort),
    region('elbow',['ElbowA'],3500,95,230,effort),
    region('right',['ShoulderB'],4200,160,310),
    region('otherElbow',['ElbowB'],3500,95,230),
    region('hip',['ThighA','ThighB'],5500,250,400),
    region('knees',['ShinA','ShinB'],4800,180,340),
    region('feet',['SoleA','SoleB'],3800,130,285)
   ]});
   r.setMode('active',{motorHandoff:true});
   return;
  }
  const p=e.transform.position;
  const root=a.jointTransform('Pivot','world').position;
  console.log('pivot '+JSON.stringify([k,root.x,root.y,root.z]));
  if(!r.active){
   if(!this.done){if(k===2)console.log('NO RIG '+r.physicalState.diagnostic);return;}
   const m=e.character;
   if(k===this.done+22)a.play('Walk');
   if(k<this.done+22)m.velocity={x:0,y:m.velocity.y,z:0};
   else m.velocity={x:0,y:m.velocity.y,z:k<this.done+95 ? -.85 : 0};
   if(k===this.done+95)a.play('Idle');
   console.log('motor '+JSON.stringify([k,p.x,p.y,p.z,m.supported]));
   return;
  }
  const floor=world.entity('1');
  const l=r.contactImpulse('PalmA',floor),h=r.contactImpulse('PalmB',floor);
  const left=r.contactImpulse('SoleA',floor),right=r.contactImpulse('SoleB',floor);
  const footA=r.body('SoleA').transform.position,footB=r.body('SoleB').transform.position;
  console.log('support '+JSON.stringify([k,footA,footB,r.body('PalmA').transform.position,r.body('PalmB').transform.position,r.body('Cranial').transform.position]));
  const q=r.body('Pivot').transform.rotation;
  const up=1-2*(q.x*q.x+q.z*q.z);
  console.log('rise '+JSON.stringify([k,p.x,p.y+.98,p.z,up,l,h,left,right,a.time]));
  if(k===1){this.supine=2*(q.w*q.x-q.y*q.z)>0;console.log('supine '+this.supine);}
  // Probe the remaining upright headroom before committing to the tuck.
  if(k===75){
   const hit=physics.sphereCast({x:root.x,y:root.y+.45,z:root.z},.2,{x:0,y:1,z:0},1.05,{ignored:[e]});
   if(hit){this.blocked=true;console.log('blocked '+hit.entity.id);}
  }
  if(this.aborted){
   if(k===this.aborted+4)console.log('afterRelease '+JSON.stringify(r.physicalState));
   return;
  }
  // If one palm stops carrying its share during the press, unload the
  // actuators instead of continuing the crouch with an unsupported chest.
  if(!this.supine && k>45 && k<110 && l+h>3 && Math.min(l,h)<.25*(l+h))this.unbalanced=(this.unbalanced??0)+1;
  else this.unbalanced=0;
  if(this.blocked || l===null || h===null || left===null || right===null || k>350 || this.unbalanced>=8){
   this.aborted=k;
   console.log('release '+k);
   r.setMode('passive',{motorHandoff:true});
   return;
  }
  if(k>=160 && !this.transferred && left+right>1){
   this.transferred=true;
   r.configureBalance({chains:[chain('A'),chain('B')],positionResponse:1,velocityResponse:.31,maximumLean:.31});
  }
  // Wait for the hips to clear the tuck before increasing ankle feedback.
  if(this.transferred && !this.balancing && up>.8 && left>0 && right>0){
   this.balancing=true;
   r.configureBalance({chains:[chain('A'),chain('B')],positionResponse:2.5,velocityResponse:.7,maximumLean:.31});
  }
  if(k>275 && up>.985 && left>0 && right>0 && Math.abs(root.y-(footA.y+footB.y)*.5-.94)<.035)this.stable++;
  else this.stable=0;
  if(this.stable===24){
   r.setMode('animation',{resumeMotor:true,fade:.32,placement:{position:[root.x,root.y-.98,root.z],rotation:[0,0,0,1]}});
   this.done=k;
  }
 }
}
