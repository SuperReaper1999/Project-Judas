#include "ScriptSystem.h"
#include "BindingProbePair.h"
#include "RuntimeWorld.h"
#include "ResourceManager.h"
#include "WorldPersistence.h"
#include "Project.h"
#include "InputSystem.h"
#include "../third_party/nlohmann/json.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <chrono>

namespace fs=std::filesystem;
using J=nlohmann::json;
int checks=0,failures=0;
void Check(bool ok,const std::string& message){++checks;if(!ok){++failures;std::cerr<<"FAIL "<<message<<'\n';}}
int main(int argc,char** argv) try {
    const bool cold=argc==3;
    const fs::path root=cold?fs::absolute(argv[2]):fs::temp_directory_path()/("judas-ai-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const bool read=cold&&std::string(argv[1])=="read";
    fs::create_directories(root/"Assets");
    if(!read)std::ofstream(root/"Assets/agent.js")<<R"JS(
import {UtilityAgent,console} from 'judas';
const definition={version:1,name:'script-test',interval:.1,actions:[
 {id:'eat',considerations:[{fact:'hunger'}]},
 {id:'hide',considerations:[{fact:'danger'}]}]};
function checkOrdinaryTick(){
 const spec={name:'Routine 🧭',interval:2,actions:[{id:'search',minCommitment:.75,cooldown:1.5},{id:'__proto__'}]};
 const fast=new UtilityAgent(spec),reference=new UtilityAgent(spec);
 const choices=[{action:'search',target:'A\\B\n🌿',facts:{}}];
 fast.tick(.025,choices);reference.tick(.025,choices);
 const stringify=JSON.stringify;
 let oldProvider=0,roundTrips=0,setterCalls=0,first,second,expected;
 const provider=()=>{oldProvider++;return choices;};
 try {
  Object.defineProperty(Object.prototype,'commitmentRemaining',{configurable:true,set:()=>setterCalls++});
  first=fast.tick(.137,provider);
  JSON.stringify=value=>{
   if(Array.isArray(value)&&value.length===0){roundTrips++;return ' [ ] ';}
   return stringify(value);
  };
  expected=reference.tick(.137,provider);
 } finally {
  JSON.stringify=stringify;
  delete Object.prototype.commitmentRemaining;
 }
 const field=Object.getOwnPropertyDescriptor(first,'commitmentRemaining');
 const own=Object.getOwnPropertyDescriptor(first.cooldowns,'__proto__');
 const equal=stringify(first)===stringify(expected)&&!first.evaluated&&!first.changed
    &&roundTrips===1&&oldProvider===0&&setterCalls===0&&first.selected!==first.previous
    &&field.writable&&field.enumerable&&field.configurable&&own.value===0&&own.writable;
 first.previous.target='edited';first.selected.action='edited';first.cooldowns.search=99;
 second=fast.tick(.113,provider);
 const fresh=stringify(second)===stringify(reference.tick(.113,provider))&&oldProvider===0;
 fast.finish('failure');reference.finish('failure');
 const reaction=fast.tick(.017,provider),control=reference.tick(.017,provider);
 const immediate=reaction.evaluated&&oldProvider===2&&reaction.cooldowns.search>1
    &&stringify(reaction)===stringify(control);
 fast.dispose();reference.dispose();
 return equal&&fresh&&immediate;
}
export default class {
 constructor(){this.state={starts:0,stops:0,updates:0,sensors:0,chosen:null};}
 make(){this.brain=new UtilityAgent(definition,{
  eat:{start:()=>this.state.starts++,update:()=>this.state.updates++,stop:()=>{this.state.stops++;console.log('AI_STOP_EAT')}},
  hide:{start:()=>this.state.starts++,update:()=>this.state.updates++,stop:()=>{this.state.stops++;console.log('AI_STOP_HIDE')}}
 },'test brain');}
 start(){this.make();
  let conversions=0,rejected=0;
  const group=[];
  const attempt=limit=>{
    try{group.push(new UtilityAgent(definition,{},'worker',limit));return true;}
    catch(e){return false;}
  };
  const invalid=[null,true,'32',17,31.5,33,{valueOf:()=>{conversions++;return 32;}}];
  this.state.invalid=invalid.filter(limit=>!attempt(limit)).length;
  // The original brain already occupies one place.
  for(let i=1;i<16;i++)group.push(new UtilityAgent(definition));
  this.state.defaultBound=!attempt(undefined);
  for(let i=16;i<32;i++)group.push(new UtilityAgent(definition,{},'worker',32));
  this.state.expandedBound=!attempt(32);
  group.pop().dispose();
  this.state.reused=!attempt(undefined)&&attempt(32);
  for(const member of group)member.dispose();
  const hostile={valueOf:()=>{conversions++;this.brain.dispose();return .1;}};
  try{this.brain.tick(hostile,[]);}catch(e){rejected++;}
  // Use an independent agent: errors intentionally fail the active action.
  const other=new UtilityAgent(definition);
  try{other.finish({toString:()=>{conversions++;other.dispose();return 'success';}});}catch(e){rejected++;}
  other.dispose();this.state.coercions=conversions;this.state.rejected=rejected;
  const completing=new UtilityAgent(definition,{eat:{update:()=>completing.finish('success')}});
  const outcome=completing.tick(.02,[{action:'eat',target:'meal',facts:{hunger:1}}]);
  this.state.completed=outcome.selected===null&&outcome.status==='success'&&outcome.reason==='action success';
  completing.dispose();
  const disposing=new UtilityAgent(definition,{eat:{start:()=>disposing.dispose()}});
  const disposed=disposing.tick(.02,[{action:'eat',target:'meal',facts:{hunger:1}}]);
  this.state.disposed=disposed.selected===null&&disposed.status==='disposed';
  this.state.ordinaryReply=checkOrdinaryTick();
 }
 restore(){this.make();this.brain.restore(this.state.saved);}
 fixedUpdate(dt){this.brain.tick(dt,()=>{this.state.sensors++;return [
 {action:'eat',target:'meal',facts:{hunger:.8}},
 {action:'hide',target:'cover',facts:{danger:.2}}];});
 const saved=this.brain.snapshot(), editable=this.brain.snapshot();
 editable.definition.actions[0].considerations[0].fact='changed by caller';
 editable.cooldowns.eat=42;
 const later=this.brain.snapshot();
 this.state.snapshotIsolation=Object.getPrototypeOf(later.definition)===Object.prototype
  && saved.definition!==later.definition && saved.cooldowns!==later.cooldowns
  && JSON.stringify(saved)===JSON.stringify(later)
  && Object.keys(later).join(',')==='activeAge,cooldowns,definition,elapsed,selected,status,untilEvaluation,version';
 this.state.saved=saved;this.state.chosen=this.brain.inspection.selected;}
}
)JS";
    AssetDatabase assets;assets.Scan(root.string(),(root/"Assets").string());
    std::string error;AssetRecord record;
    if(!read)Check(assets.Track((root/"Assets/agent.js").string(),record,error),"ordinary registered definition consumer");
    else {const auto* found=assets.FindByRelativePath("Assets/agent.js");Check(found!=nullptr,"cold process rediscovers exact script asset");if(!found)return 2;record=*found;}
    Scene scene;auto& npc=scene.CreateObject("NPC");npc.scripts.push_back({1,record.id,true,"{}"});const auto id=npc.id;
    ResourceManager resources(nullptr,&assets);RuntimeWorld world;ProjectSettings project;world.ConfigureProject(project);
    InputSystem input;
    if(read){
        std::ifstream file(root/"save.snapshot",std::ios::binary);
        const std::string bytes{std::istreambuf_iterator<char>(file),{}};
        GameSnapshot saved;Scene restored;
        const bool loaded=DecodeGameSnapshot(bytes,saved,error)&&WorldPersistence::SceneFrom(saved.participants,restored,error)&&
            world.Build(restored,&resources,error,nullptr,nullptr,true)&&WorldPersistence::Prepare(world,error)&&
            WorldPersistence::Restore(world,saved.participants,error);
        Check(loaded,"fresh process accepts modern physical/script participants: "+error);
        if(!loaded)return 2;
    } else {
        const bool built=world.Build(scene,&resources,error);
        Check(built,"script-owned world builds: "+error);
        if(!built)return 2;
    }
    for(int i=0;i<(read?1:6);++i)world.FixedScripts(&input,.02f);
    auto* scripts=world.Scripts();Check(scripts&&scripts->Diagnostics().empty(),"script lifecycle and native calls remain fault-free");
    const auto state=scripts->Capture();Check(state.size()==1,"one script owner captured");
    if(state.empty())return 2;
    const auto values=J::parse(state[0].json);std::cout<<"STATE "<<values.dump()<<'\n';
    Check(values.value("invalid",0)==7,"invalid slot limits reject without coercion or allocation");
    Check(values.value("defaultBound",false),"default creation rejects agent 17");
    Check(values.value("expandedBound",false),"explicit larger group accepts 32 and rejects 33");
    Check(values.value("reused",false),"disposal frees capacity without changing the default");
    Check(values.value("disposed",false),"disposal from action start leaves no running result or dangling owner");
    Check(values.value("completed",false),"update-to-finish returns the actual completed outcome");
    Check(values.value("snapshotIsolation",false),"AI snapshots preserve own key order and return independent mutable data");
    Check(values.value("ordinaryReply",false),"ordinary replies match the JSON route, preserve own data and react on the next tick");
    Check(values.value("coercions",-1)==0&&values.value("rejected",0)==2,"coercion cannot dispose a native agent during a borrowed call");
    Check(values.at("chosen").at("action")=="eat"&&values.at("chosen").at("target")=="meal","real native choice retains target identity");
    Check(values.at("sensors").get<int>()==2,"lazy sensing cadence survives ordinary and restored ticks");
    const auto& continuation=values.at("saved");
    Check(std::abs(continuation.at("elapsed").get<double>()-(read?.14:.12))<1e-6 &&
          std::abs(continuation.at("activeAge").get<double>()-(read?.12:.10))<1e-6,
          "actual native decision clock and commitment continue rather than restarting");
    Check(values.at("starts").get<int>()==(read?2:1),"restored action reenters exactly once; ordinary action remains committed");
    Check(values.at("updates").get<int>()==(read?7:6),"action updates still execute on every fixed tick, including cold restore");
    const auto inspection=scripts->AIInspections();Check(inspection.size()==1&&inspection[0].entity==id&&inspection[0].slot==1,"editor sees owning entity/slot and live native decision");
    Check(inspection.size()==1&&inspection[0].stamp.tick==(read?1:6)&&
          (read?inspection[0].stamp.evaluationTick==0:inspection[0].stamp.evaluationTick>0),
          "ordinary ticks advance the observation stamp without recording a decision");
    if(!read){
        GameSnapshot snapshot;snapshot.project="utility-ai-test";snapshot.scene="Scenes/main.judas";snapshot.content=std::string(64,'a');
        Check(WorldPersistence::Capture(world,snapshot.participants,error),"native AI snapshot travels in ordinary modern project state");
        std::ofstream(root/"save.snapshot",std::ios::binary)<<EncodeGameSnapshot(snapshot);
        const auto saved=scripts->Capture();Check(scripts->Reload(true,error),"deliberate script reload preserves declared state");world.FixedScripts(&input,.02f);
        Check(scripts->Diagnostics().empty()&&scripts->AIInspections().size()==1,"reload retires old agent rather than accumulating duplicate owners");
        world.DestroyEntity(id,&error);
        Check(!world.RuntimeDefinition(id),"destroyed owner is unpublished immediately");
        world.FixedScripts(&input,.02f);
        Check(scripts->AIInspections().empty(),"normal lifecycle synchronization retires native AI without an explicit script destroy callback");
    }
    world.Destroy();
    if(!cold) {
        // These two engine fixtures deliberately pass a raw handle between slots.
        BindingProbePair probes(root/"ownership", "");
        const auto &ownerAsset=probes.owner, &foreignAsset=probes.foreign;
        Check(!ownerAsset.id.empty()&&!foreignAsset.id.empty()&&ownerAsset.id!=foreignAsset.id,
              "registered distinct raw owner and foreign scripts");
        ResourceManager probeResources(nullptr,&probes.assets);
        Scene isolated;auto ownerId=isolated.CreateObject("owner").id;
        isolated.Find(ownerId)->scripts.push_back({1,ownerAsset.id,true,"{}"});
        auto foreignId=isolated.CreateObject("foreign").id;
        isolated.Find(foreignId)->scripts.push_back({1,foreignAsset.id,true,"{}"});
        RuntimeWorld ownership;ownership.ConfigureProject(project);
        const bool built=ownership.Build(isolated,&probeResources,error);
        Check(built,"independent owners construct: "+error);
        if(!built)return 2;
        ownership.FixedScripts(&input,.02f);
        auto captures=ownership.Scripts()->Capture();
        Check(ownership.Scripts()->Diagnostics().empty()&&captures.size()==2&&J::parse(captures[1].json).at("rejected")==7&&
              ownership.Scripts()->AIInspections().size()==1,"all foreign observation/mutation/disposal operations reject before changing the live owner");
        ownership.DestroyEntity(ownerId,&error);ownership.FixedScripts(&input,.02f);
        captures=ownership.Scripts()->Capture();
        Check(captures.size()==1&&J::parse(captures[0].json).at("retirements")==1&&
              ownership.Scripts()->AIInspections().empty(),"unhandled owner removal runs cleanup exactly once at the normal lifecycle boundary");
        ownership.Destroy();
    }
    if(!cold)fs::remove_all(root);
    std::cout<<"Utility AI script: "<<checks<<" checks, "<<failures<<" failures\n";
    return failures?1:0;
} catch(const std::exception& e) {
    std::cerr<<"Utility AI script: "<<e.what()<<'\n';
    return 2;
}
