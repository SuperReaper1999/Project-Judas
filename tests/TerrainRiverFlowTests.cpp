#include "AssetDatabase.h"
#include "EngineHost.h"
#include "JobSystem.h"
#include "Project.h"
#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "SaveStorage.h"
#include "SceneSerialization.h"
#include "ScriptSystem.h"
#include "Simulation.h"
#include "WorldPersistence.h"
#include "editor/EditorContext.h"
#include "editor/EditorDocument.h"
#include "editor/EditorPanels.h"
#include "editor/LakeBrush.h"
#include "fluid/GameWaterRuntime.h"
#include "fluid/GameWaterCoupling.h"
#include "../third_party/nlohmann/json.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
namespace fs=std::filesystem;using Json=nlohmann::json;
int failures=0;
void Check(bool ok,const std::string& message){if(!ok){++failures;std::cerr<<"FAIL river: "<<message<<'\n';}}
int main(int argc,char**argv){
 const std::string mode=argc==3?argv[1]:"local";bool write=mode=="--river-write",read=mode=="--river-read";
 if(argc!=1&&!(argc==3&&(write||read))){std::cerr<<"usage: judas_terrain_river_flow_tests [--river-write DIR | --river-read DIR]\n";return 2;}
 const auto root=argc==3?fs::absolute(argv[2]):fs::temp_directory_path()/("judas-river-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
 fs::create_directories(root);const auto projectFile=fs::path(__FILE__).parent_path().parent_path()/"projects/terrain_river_demo/terrain_river_demo.judasproj";
 Project project;std::string error;Check(project.Load(projectFile.string(),error),"load example project: "+error);
 AssetDatabase assets;assets.Scan(project.RootDir(),project.AssetsDir());Check(assets.Problems().empty(),"registered example assets");
 EditorDocument doc;Check(doc.Load(project.StartupScenePath(),error),"load example scene: "+error);if(failures)return 1;
 EntityId water=0,body=0;for(const auto&o:doc.GetScene().Objects()){if(o.fluidVolume)water=o.id;if(o.name=="Floating marker")body=o.id;}
 Check(water&&body,"project grid and float exist");if(!water||!body)return 1;
 EngineHost host;EditorPanelState panels;EditorRequests requests;doc.Select(water);EditorContext ctx{doc,project,panels,requests,host,assets};LakeBrush::Draft brush;
 Check(LakeBrush::Load(brush,ctx,error)&&brush.shape==LakeBrush::Draft::River&&brush.mode==LakeBrush::Draft::Mode::Advanced&&brush.reaches.size()==3&&brush.water==water,"example reopens the actual Advanced River Brush recipe: "+error);
 JobSystem jobs(2);ResourceManager resources(nullptr,&assets,&jobs);RuntimeWorld world;world.ConfigureProject(project.Settings());GameSnapshot snapshot;bool built=false;
 if(read){std::ifstream in(root/"river.snapshot",std::ios::binary);std::string bytes{std::istreambuf_iterator<char>(in),{}};Scene saved;
  built=DecodeGameSnapshot(bytes,snapshot,error)&&WorldPersistence::SceneFrom(snapshot.participants,saved,error)&&world.Build(saved,&resources,error,nullptr,nullptr,true)&&WorldPersistence::Prepare(world,error)&&WorldPersistence::Restore(world,snapshot.participants,error);
 }else built=world.Build(doc.GetScene(),&resources,error);
 Check(built,"build or restore actual authored river: "+error);if(!built)return 1;
 InputSystem input;Check(input.SetMap(project.Settings().input,error),"load project input map");
 auto tick=[&](RuntimeWorld&w,InputSystem&in,int step,bool toggles){in.BeginFrame();in.SetPhysical("key:F",toggles&&(step==360||step==420));in.BeginFixedStep();StepAuthoritativeWorld(w,in,1.f/60);};
 auto grid=[&](RuntimeWorld&w){return w.GridWater()->Find(water);};
 auto pos=[&](RuntimeWorld&w){return w.Physics().GetTransform(w.RuntimeBody(body)).position;};
 auto state=[&](RuntimeWorld&w){auto entries=w.Scripts()->Capture();return entries.empty()?Json::object():Json::parse(entries.front().json);};
 auto air=[&](RuntimeWorld&w){auto*g=grid(w);double sum=g->ExteriorAirMass();for(const auto&c:g->Cells())sum+=c.airMass;return sum;};
 auto sample=[&](RuntimeWorld&w){auto*g=grid(w);auto p=w.Physics().GetTransform(w.RuntimeBody(body));auto v=w.Physics().GetLinearVelocity(w.RuntimeBody(body));auto a=w.Physics().GetAngularVelocity(w.RuntimeBody(body));auto stream=g->Velocity({0,1,.6f});
  return Json{{"x",p.position.x},{"y",p.position.y},{"z",p.position.z},{"qw",p.rotation.w},{"qx",p.rotation.x},{"qy",p.rotation.y},{"qz",p.rotation.z},{"vx",v.x},{"vy",v.y},{"vz",v.z},{"wx",a.x},{"wy",a.y},{"wz",a.z},{"flowX",stream.x},{"quantity",g->Quantity()},{"added",g->AddedQuantity()},{"removed",g->RemovedQuantity()},{"air",air(w)},{"script",state(w)}};};
 auto same=[&](RuntimeWorld&w,const Json&expected){auto actual=sample(w);bool ok=true;for(auto it=expected.begin();it!=expected.end();++it){if(it.key()=="script"){if(actual[it.key()]!=it.value()){std::cerr<<"mismatch "<<it.key()<<" expected="<<it.value()<<" got="<<actual[it.key()]<<'\n';ok=false;}}else if(std::abs(actual[it.key()].get<double>()-it.value().get<double>())>1e-5){std::cerr<<"mismatch "<<it.key()<<" expected="<<it.value()<<" got="<<actual[it.key()]<<'\n';ok=false;}}return ok;};
 auto healthy=[&](RuntimeWorld&w){if(w.Scripts())for(const auto&d:w.Scripts()->Diagnostics())std::cerr<<d.message<<'\n';return w.GridWater()&&w.GridWater()->Error().empty()&&w.Scripts()&&w.Scripts()->Diagnostics().empty();};
 auto balance=[&](RuntimeWorld&w,double initial,double initialAir){auto*g=grid(w);const auto st=state(w);if(!st.contains("held"))return false;double held=st["held"].get<double>();
  bool ok=held>=-1e-9&&held<=.5+1e-9&&std::abs(g->Quantity()+held-(initial+.25))<1e-6&&std::abs(held-(.25+g->RemovedQuantity()-g->AddedQuantity()))<1e-6&&std::abs(g->Quantity()-(initial+g->AddedQuantity()-g->RemovedQuantity()))<1e-6&&std::abs(air(w)-initialAir)<1e-6*std::max(1.,std::abs(initialAir));
  for(const auto&c:g->Cells())ok&=c.water>=-1e-10&&c.water<=c.capacity+1e-10&&c.displaced>=0&&c.airMass>=0;
  return ok;};
 if(read){const auto expected=Json::parse(snapshot.metadata);const double initial=expected["initial"],initialAir=expected["initialAir"];bool balanced=true;
  for(int i=360;i<600;i++){tick(world,input,i,true);balanced&=balance(world,initial,initialAir);if(i==360)Check(!state(world).value("running",true)&&same(world,expected["first"]),"first resumed step stops pump with saved stock and body");if(i==419)Check(same(world,expected["mid"]),"cold paused-pump state matches");if(i==420)Check(state(world).value("running",false),"cold pump resumes on input");}
  Check(balanced&&same(world,expected["end"])&&healthy(world),"cold river, stock, receipts and body match uninterrupted continuation");
 }else{
  auto scene=doc.GetScene();scene.Find(water)->scripts[0].properties="{\"enabled\":false}";RuntimeWorld quiet;quiet.ConfigureProject(project.Settings());
  if(!quiet.Build(scene,&resources,error)){Check(false,"build quiet control: "+error);return 1;}
  InputSystem other;Check(other.SetMap(project.Settings().input,error),"control input map");double initial=grid(world)->Quantity(),initialAir=air(world),beforeOffAdded=0,beforeOffRemoved=0,at120=0,at240=0,at540=0,removed120=0,removed240=0,removed540=0;bool balanced=true,stopped=true;float maxDeltaX=0,maxSpeedX=0,maxDiff=0,maxImmersion=0;Json first,mid;
  for(int i=0;i<600;i++){
   tick(world,input,i,true);tick(quiet,other,i,false);auto*g=grid(world);balanced&=balance(world,initial,initialAir);
   auto p=pos(world),q=pos(quiet);maxDeltaX=std::max(maxDeltaX,p.x-q.x);maxDiff=std::max(maxDiff,glm::length(p-q));
   maxSpeedX=std::max(maxSpeedX,g->Velocity({0,1,.6f}).x-grid(quiet)->Velocity({0,1,.6f}).x);
   glm::vec3 centre;maxImmersion=std::max(maxImmersion,g->ImmersedBox(JudasWater::ReadBox(world.Physics(),world.RuntimeBody(body),glm::vec3(.2f)),centre));
   if(i==119){at120=g->AddedQuantity();removed120=g->RemovedQuantity();}
   if(i==239){at240=g->AddedQuantity();removed240=g->RemovedQuantity();}
   if(i==539){at540=g->AddedQuantity();removed540=g->RemovedQuantity();}
   if(i==359){beforeOffAdded=g->AddedQuantity();beforeOffRemoved=g->RemovedQuantity();}
   if(i==360)stopped&=!state(world).value("running",true);
   if(i==420)stopped&=state(world).value("running",false);
   if(i>=360&&i<420)stopped&=g->AddedQuantity()==beforeOffAdded&&g->RemovedQuantity()==beforeOffRemoved;
   if(i==359&&write){snapshot.project="terrain-river";snapshot.scene="river";snapshot.content=std::string(64,'a');Check(WorldPersistence::Capture(world,snapshot.participants,error),"capture river world and finite stock: "+error);}
   if(i==360&&write)first=sample(world);
   if(i==419&&write)mid=sample(world);
   if(i==599&&write){snapshot.metadata=Json{{"initial",initial},{"initialAir",initialAir},{"first",first},{"mid",mid},{"end",sample(world)}}.dump();std::ofstream out(root/"river.snapshot",std::ios::binary);out<<EncodeGameSnapshot(snapshot);Check(bool(out),"write cold snapshot");}
  }
  auto*g=grid(world);std::cout<<"river initial="<<initial<<" added="<<g->AddedQuantity()<<" removed="<<g->RemovedQuantity()<<" quantity="<<g->Quantity()<<" held="<<state(world).value("held",-1.)<<" downstreamX="<<maxDeltaX<<" bodyDiff="<<maxDiff<<" flowDiffX="<<maxSpeedX<<" maxImmersion="<<maxImmersion<<" windows="<<at120<<","<<at240-at120<<","<<beforeOffAdded-at240<<","<<at540-beforeOffAdded<<","<<g->AddedQuantity()-at540<<" drainWindows="<<removed120<<","<<removed240-removed120<<","<<beforeOffRemoved-removed240<<","<<removed540-beforeOffRemoved<<","<<g->RemovedQuantity()-removed540<<" stopped="<<stopped<<'\n';
  Check(healthy(world)&&healthy(quiet)&&balanced&&stopped,"both worlds healthy; finite water/air and pause receipts hold each step");
  Check(g->AddedQuantity()>1&&g->RemovedQuantity()>1&&at120>.01&&at240-at120>.01&&beforeOffAdded-at240>.01&&at540-beforeOffAdded>.01&&g->AddedQuantity()-at540>.01&&removed120>.01&&removed240-removed120>.01&&beforeOffRemoved-removed240>.01&&removed540-beforeOffRemoved>.01&&g->RemovedQuantity()-removed540>.01,"source and drain keep exchanging across active windows and resume after the pause");
  Check(maxSpeedX>.001f&&maxDeltaX>.01f&&maxImmersion>.01f,"downstream water and an immersed marker move relative to quiet");quiet.Destroy();
  // If the inlet is physically obstructed, the finite tank fills and throttles
  // the outlet instead of silently deleting water or inventing more capacity.
  auto blockedScene=doc.GetScene();auto& obstruction=blockedScene.CreateObject("Blocked inlet");obstruction.transform.position={-3.6f,1.35f,0};obstruction.body=SceneBodyComponent{};obstruction.body->halfExtents=glm::vec3(.85f);
  RuntimeWorld blocked;blocked.ConfigureProject(project.Settings());
  if(!blocked.Build(blockedScene,&resources,error)){Check(false,"build obstructed inlet: "+error);return 1;}
  InputSystem blockedInput;Check(blockedInput.SetMap(project.Settings().input,error),"blocked input map");double blockedInitial=grid(blocked)->Quantity(),blockedAir=air(blocked);bool blockedBalance=true;
  for(int i=0;i<180;i++){tick(blocked,blockedInput,i,false);blockedBalance&=balance(blocked,blockedInitial,blockedAir);}
  auto*bg=grid(blocked);std::cout<<"blocked added="<<bg->AddedQuantity()<<" removed="<<bg->RemovedQuantity()<<" held="<<state(blocked).value("held",-1.)<<'\n';
  Check(healthy(blocked)&&blockedBalance&&bg->AddedQuantity()<1e-8&&std::abs(state(blocked).value("held",0.)-.5)<1e-5&&std::abs(bg->RemovedQuantity()-.25)<1e-5,"blocked inlet fills the finite tank and stops further draining");blocked.Destroy();
 }
 world.Destroy();resources.Shutdown();if(argc==1)fs::remove_all(root);std::cout<<"river flow failures="<<failures<<'\n';return failures?1:0;
}
