#include "ScriptSystem.h"
#include "RuntimeWorld.h"
#include "ResourceManager.h"
#include "Project.h"
#include "InputSystem.h"
#include "Simulation.h"
#include "Window.h"
#include "../third_party/nlohmann/json.hpp"
#include <filesystem>
#include <fstream>
#include <chrono>
#include <iostream>
namespace fs=std::filesystem;
using J=nlohmann::json;
int checks=0,failures=0;
void Check(bool value,const char* label){++checks;if(!value){++failures;std::cerr<<"FAIL "<<label<<'\n';}}
int main() try {
 const auto root=fs::temp_directory_path()/("judas-ai-sense-script-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
 fs::create_directories(root/"Assets");
 std::ofstream(root/"Assets/npc.js")<<R"JS(
import {AISenses,AITargetReservations,UtilityAgent,entity} from 'judas';
const definition={interval:.1,actions:[{id:'eat',weight:2},{id:'idle',weight:.1}]};
function checkRepeatedQuery(origin){
 const sensor=new AISenses({interval:.2,maxResults:2,maxRaycasts:2});
 let hooks=0;
 const point={toJSON(){hooks++;return origin;}};
 const options={requiredTags:['food'],visibility:true};
 try {
  const initial=sensor.sample(point,10,options);
  sensor.sample(point,10,options);
  const repeat=sensor.sample(point,10,options);
  if(initial.cached||!repeat.cached||!repeat.stale||repeat.age!==0||repeat.raycasts!==0||
     initial.targets.length!==1||repeat.targets.length!==1||initial.targets===repeat.targets||
     initial.targets[0].position===repeat.targets[0].position||hooks!==3)
   throw new Error('repeated query changed hooks, freshness or ownership');
  repeat.targets[0].position.x=900;
  repeat.targets.length=0;
  if(sensor.sample(point,10,options).targets[0].position.x!==initial.targets[0].position.x)
   throw new Error('mutating a repeated query result changed subsequent observations');
  const changed=sensor.sample(point,0,options);
  const back=sensor.sample(point,10,options);
  if(changed.cached||changed.targets.length||back.cached||back.targets.length!==1||hooks!==6)
   throw new Error('switching request did not force current sensing');
  let denied=0;
  try{sensor.sample(point,10,{requiredTags:['retired food']});}catch(e){denied++;}
  const stringify=JSON.stringify;
  try {
   JSON.stringify=()=>'{"origin":{"x":0,"y":0,"z":0},"radius":10,"radius":11}';
   try{sensor.sample(point,10,options);}catch(e){denied++;}
  } finally {JSON.stringify=stringify;}
  return denied===2&&hooks===7&&sensor.sample(point,10,options).cached;
 } finally {sensor.dispose();}
}
export default class {
 constructor({entity}){this.entity=entity;this.state={eaten:0,observed:0,unknown:0,decisions:0};}
 start(){this.senses=new AISenses({interval:.2,maxResults:4,maxRaycasts:2});
 this.budget=new AISenses({interval:.2,maxResults:4,maxRaycasts:0});
 this.claims=new AITargetReservations();this.hasClaim=false;
 this.brain=new UtilityAgent(definition,{
 eat:{start:(ctx,s)=>{this.hasClaim=this.claims.acquire(s.target,.8);},
 update:(dt,ctx,s)=>{
  const food=entity(s.target);
  if(!this.hasClaim||!food?.valid||!this.claims.acquire(s.target,.8)){this.brain.finish('failure');return;}
  const p=this.entity.transform.position,q=food.transform.position;
  const d=Math.hypot(q.x-p.x,q.y-p.y,q.z-p.z);
  if(d<.7){food.destroy();this.state.eaten++;this.brain.finish('success');return;}
  this.entity.setKinematicVelocity({x:(q.x-p.x)/d,y:(q.y-p.y)/d,z:(q.z-p.z)/d},{x:0,y:0,z:0});
 },stop:(ctx,s)=>{this.claims.release(s.target);this.hasClaim=false;if(this.entity.valid)this.entity.setKinematicVelocity({x:0,y:0,z:0},{x:0,y:0,z:0});}},
 idle:{update:()=>this.entity.setKinematicVelocity({x:0,y:0,z:0},{x:0,y:0,z:0})}
 });}
 destroy(){
  let denied=0;
  for(const operation of [()=>this.claims.acquire('during-destroy',1),()=>new AITargetReservations(),()=>new AISenses(),()=>new UtilityAgent(definition)]) {
   try{operation();}catch(error){if(String(error).includes('retiring'))denied++;}
  }
  globalThis.retirementGuards=denied;
  this.senses.dispose();this.budget.dispose();this.brain.dispose();this.claims.dispose();globalThis.senseCleanups=(globalThis.senseCleanups||0)+1;}
 fixedUpdate(dt){this.state.cleanups=globalThis.senseCleanups||0;this.state.retirementGuards=globalThis.retirementGuards||0;this.brain.tick(dt,()=>{
  this.state.decisions++;
  const options={requiredTags:['food'],visibility:true};
  const sensed=this.senses.sample(this.entity.transform.position,10,options);
  this.state.observed+=sensed.targets.length;
  const unknown=this.budget.sample(this.entity.transform.position,10,options);
  this.state.unknown+=unknown.targets.filter(t=>t.visible===null).length;
  if(unknown.targets.length&&!this.state.checkedObservation){
   this.state.checkedRepeatedQuery=checkRepeatedQuery(this.entity.transform.position);
   const first=unknown.targets[0], id=first.entityId, x=first.position.x;
   if(Object.keys(unknown).join(',')!=='age,cached,candidatesConsidered,queryCandidates,raycasts,sampledAt,stale,targets,truncated'||
      Object.keys(first).join(',')!=='distance,entityId,position,visible'||
      Object.keys(first.position).join(',')!=='x,y,z'||typeof id!=='string'||first.visible!==null)
     throw new Error('unexpected observation schema');
   first.position.x=999;first.entityId='changed';unknown.targets.length=0;
   const copy=this.budget.sample(this.entity.transform.position,10,options);
   if(!copy.cached||!copy.stale||copy.raycasts!==0||copy.targets[0].position.x!==x||copy.targets[0].entityId!==id)
     throw new Error('cached observation did not own its values');
   this.state.checkedObservation=true;
  }
  return [{action:'idle',target:'',facts:{}},...sensed.targets.map(t=>({action:'eat',target:t.entityId,facts:{},
   eligible:t.visible===true&&this.claims.available(t.entityId),reason:'Occluded, unknown or reserved'}))];
 });}
}
)JS";
 AssetDatabase assets;assets.Scan(root.string(),(root/"Assets").string());AssetRecord script;std::string error;
 Check(assets.Track((root/"Assets/npc.js").string(),script,error),"ordinary registered consumer script");
 ProjectSettings project;unsigned tag=0;project.classification.tags.Add("food",tag);
 Scene scene;std::vector<SceneObjectId> actors;
 for(float x:{-1.f,1.f}){auto& npc=scene.CreateObject("NPC");actors.push_back(npc.id);npc.transform.position={x,0,0};
  npc.body=SceneBodyComponent{};npc.body->motion=SceneBodyMotion::Kinematic;npc.body->halfExtents={.2f,.2f,.2f};npc.scripts.push_back({1,script.id,true,"{}"});}
 auto& meal=scene.CreateObject("last meal");const auto mealId=meal.id;meal.transform.position={0,0,3};meal.tags=CategoryBit(tag);meal.body=SceneBodyComponent{};meal.body->halfExtents={.2f,.2f,.2f};
 ResourceManager resources(nullptr,&assets);RuntimeWorld world;world.ConfigureProject(project);
 const bool built=world.Build(scene,&resources,error,&project.classification);
 Check(built,"two physical NPCs and one tagged food target build");
 if(!built){std::cerr<<error<<'\n';return 2;}
 InputSystem input;
 Window window;window.SetTestInputMode(true);
 Check(world.IsBuilt(),"ordinary played-world session starts");
 for(int i=0;i<180;++i)StepPlayedWorld(world,window,.05f);
 Check(world.Scripts()&&world.Scripts()->Diagnostics().empty(),"sensing, decisions, leases and physical movement execute in the script runtime without faults");
 unsigned eaten=0,observed=0,unknown=0;for(const auto& r:world.Scripts()->Capture()){
  const auto s=J::parse(r.json);Check(s.value("checkedObservation",false),"ordered observation data and independent cached target records");
  Check(s.value("checkedRepeatedQuery",false),"repeated and changed queries preserve hooks, current sensing and strict rejection");
  std::cout<<"NPC "<<r.entity<<" "<<s.dump()<<'\n';eaten+=s.at("eaten").get<unsigned>();observed+=s.at("observed").get<unsigned>();unknown+=s.at("unknown").get<unsigned>();
 }
 Check(observed>0&&unknown>0,"real spatial observations include explicit unknown LOS when the ray budget is zero");
 Check(eaten==1&&!world.RuntimeDefinition(mealId),"two independently owned agents cannot both consume the same actual physical target");
 const auto a=world.Physics().GetTransform(world.RuntimeBody(actors[0])).position;
 const auto b=world.Physics().GetTransform(world.RuntimeBody(actors[1])).position;
 Check(a.z>1||b.z>1,"winning action causes actual MK2 movement, not a cached action-name assertion");
 world.DestroyEntity(actors[0],&error);world.FixedScripts(&input,.05f);
 Check(world.Scripts()->Diagnostics().empty(),"owned sensors can dispose after unpublication without faulting later project cleanup");
 const auto remaining=world.Scripts()->Capture();
 Check(remaining.size()==1&&J::parse(remaining[0].json).value("retirementGuards",0)==4,"retiring project callbacks cannot create agents/sensors/scopes or acquire new leases");
 Check(remaining.size()==1&&J::parse(remaining[0].json).value("cleanups",0)==1,"project cleanup after sensor disposal executes exactly once");
 world.Destroy();fs::remove_all(root);std::cout<<checks<<" AI sensing/script checks, "<<failures<<" failures\n";return failures?1:0;
} catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}
