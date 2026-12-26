#include "AssetDatabase.h"
#include "JobSystem.h"
#include "Project.h"
#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "SaveStorage.h"
#include "SceneSerialization.h"
#include "ScriptSystem.h"
#include "Simulation.h"
#include "WorldPersistence.h"
#include "fluid/GameWaterRuntime.h"
#include "fluid/GameWaterCoupling.h"
#include "terrain/TerrainBrush.h"
#include "../third_party/nlohmann/json.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
namespace fs=std::filesystem;using Json=nlohmann::json;
int failures=0;
void Check(bool ok,const std::string& what){if(!ok){++failures;std::cerr<<"FAIL river slope: "<<what<<'\n';}}
int main(int argc,char**argv){
 const std::string mode=argc==3?argv[1]:"local";const bool write=mode=="--slope-write",read=mode=="--slope-read";
 if(argc!=1&&!(argc==3&&(write||read))){std::cerr<<"usage: judas_terrain_river_slope_tests [--slope-write DIR | --slope-read DIR]\n";return 2;}
 const auto root=argc==3?fs::absolute(argv[2]):fs::temp_directory_path()/("judas-slope-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));fs::create_directories(root);
 const auto file=fs::path(__FILE__).parent_path().parent_path()/"projects/terrain_river_demo/terrain_river_demo.judasproj";
 Project project;std::string error;Check(project.Load(file.string(),error),"load project: "+error);AssetDatabase assets;assets.Scan(project.RootDir(),project.AssetsDir());Scene scene;Check(LoadSceneFromFile(project.StartupScenePath(),scene,error),"load scene: "+error);if(failures)return 1;
 EntityId water=0,body=0;for(const auto&o:scene.Objects()){if(o.fluidVolume)water=o.id;if(o.name=="Floating marker")body=o.id;}Check(water&&body,"authored grid and marker");if(!water||!body)return 1;
 JobSystem jobs(2);ResourceManager resources(nullptr,&assets,&jobs);RuntimeWorld world;world.ConfigureProject(project.Settings());GameSnapshot snapshot;bool built=false;
 if(read){std::ifstream in(root/"slope.snapshot",std::ios::binary);std::string bytes{std::istreambuf_iterator<char>(in),{}};Scene saved;built=DecodeGameSnapshot(bytes,snapshot,error)&&WorldPersistence::SceneFrom(snapshot.participants,saved,error)&&world.Build(saved,&resources,error,nullptr,nullptr,true)&&WorldPersistence::Prepare(world,error)&&WorldPersistence::Restore(world,snapshot.participants,error);}
 else built=world.Build(scene,&resources,error);
 Check(built,"build/restore: "+error);if(!built)return 1;
 InputSystem input;Check(input.SetMap(project.Settings().input,error),"input map");
 auto tick=[&](RuntimeWorld&w,InputSystem&i){w.AdvanceRuntimeTerrain();i.BeginFrame();i.BeginFixedStep();StepAuthoritativeWorld(w,i,1.f/60);};
 auto grid=[&](RuntimeWorld&w){return w.GridWater()->Find(water);};
 auto height=[&](RuntimeWorld&w,float x){auto h=w.Physics().Raycast({x,3,.8f},{0,-1,0},6);return h.hit&&w.LiveTerrain().OwnerOf(h.body)==1?h.point.y:-99.f;};
 auto air=[&](RuntimeWorld&w){double n=grid(w)->ExteriorAirMass();for(const auto&c:grid(w)->Cells())n+=c.airMass;return n;};
 auto state=[&](RuntimeWorld&w){auto e=w.Scripts()->Capture();return e.empty()?Json::object():Json::parse(e.front().json);};
 auto sample=[&](RuntimeWorld&w){auto*g=grid(w);auto p=w.Physics().GetTransform(w.RuntimeBody(body));auto v=w.Physics().GetLinearVelocity(w.RuntimeBody(body));auto a=w.Physics().GetAngularVelocity(w.RuntimeBody(body));return Json{{"h-2",height(w,-2)},{"h0",height(w,0)},{"h2",height(w,2)},{"x",p.position.x},{"y",p.position.y},{"z",p.position.z},{"qw",p.rotation.w},{"qx",p.rotation.x},{"qy",p.rotation.y},{"qz",p.rotation.z},{"vx",v.x},{"vy",v.y},{"vz",v.z},{"wx",a.x},{"wy",a.y},{"wz",a.z},{"flow",g->Velocity({0,1,.6f}).x},{"quantity",g->Quantity()},{"added",g->AddedQuantity()},{"removed",g->RemovedQuantity()},{"air",air(w)},{"script",state(w)}};};
 auto same=[&](RuntimeWorld&w,const Json&e){auto actual=sample(w);bool ok=true;for(auto it=e.begin();it!=e.end();++it){if(it.value().is_number())ok&=std::abs(actual[it.key()].get<double>()-it.value().get<double>())<1e-5;else ok&=actual[it.key()]==it.value();}return ok;};
 auto balance=[&](RuntimeWorld&w,double initial,double initialAir){auto*g=grid(w);auto s=state(w);if(!s.contains("held"))return false;double held=s["held"].get<double>();bool ok=held>=-1e-9&&held<=.5+1e-9&&std::abs(g->Quantity()+held-initial-.25)<1e-6&&std::abs(held-.25-g->RemovedQuantity()+g->AddedQuantity())<1e-6&&std::abs(air(w)-initialAir)<1e-6*std::max(1.,std::abs(initialAir));for(const auto&c:g->Cells())ok&=c.water>=-1e-10&&c.water<=c.capacity+1e-10&&c.displaced>=0&&c.airMass>=0;return ok;};
 auto dry=[&](RuntimeWorld&w){auto*g=grid(w);return !g->WetPoint({-5.1f,1,0})&&!g->WetPoint({5.1f,1,0})&&!g->WetPoint({0,1,2.1f})&&!g->WetPoint({0,1,-2.1f})&&!g->WetPoint({0,1.7f,0});};
 auto healthy=[&](RuntimeWorld&w){if(w.Scripts())for(const auto&d:w.Scripts()->Diagnostics())std::cerr<<d.message<<'\n';return w.GridWater()&&w.GridWater()->Error().empty()&&w.Scripts()&&w.Scripts()->Diagnostics().empty();};
 auto slope=[&](RuntimeWorld&w){TerrainV2::SurfaceBrush b;b.radius=6;b.strength=.4f;bool ok=w.LiveTerrain().Surface(1,{-4,0,0},b,error);if(ok)ok=w.LiveTerrain().Wait(1,error);Check(ok,"bounded terrain brush publishes: "+error);};
 if(read){auto expected=Json::parse(snapshot.metadata);double initial=expected["initial"],initialAir=expected["initialAir"];bool bounded=true;Check(height(world,-2)>height(world,0)+.08f&&height(world,0)>height(world,2)+.05f,"cold terrain slope restored");for(int i=300;i<600;i++){tick(world,input);bounded&=balance(world,initial,initialAir)&&dry(world);if(i==300)Check(same(world,expected["first"]),"first cold step matches");}Check(bounded&&same(world,expected["end"])&&healthy(world),"cold flow, receipts, terrain and marker match");}
 else{
  RuntimeWorld quiet,level;quiet.ConfigureProject(project.Settings());level.ConfigureProject(project.Settings());auto quietScene=scene;quietScene.Find(water)->scripts[0].properties="{\"enabled\":false}";Check(quiet.Build(quietScene,&resources,error),"build slope undriven control: "+error);Check(level.Build(scene,&resources,error),"build level driven control: "+error);InputSystem qi,li;Check(qi.SetMap(project.Settings().input,error)&&li.SetMap(project.Settings().input,error),"control inputs");if(failures)return 1;
  slope(world);slope(quiet);const float a=height(world,-2),b=height(world,0),c=height(world,2);Check(a>b+.08f&&b>c+.05f&&std::abs(height(level,-2)-height(level,2))<.01f,"actual terrain collider slopes downstream against level control");
  const double initial=grid(world)->Quantity(),initialAir=air(world);bool bounded=true;float maxDx=0,maxFlow=0,maxImmersion=0,maxLevelDifference=0,lateDx=0,lateFlow=0;double addedAt300=0,removedAt300=0;Json first;
  for(int i=0;i<600;i++){tick(world,input);tick(quiet,qi);tick(level,li);auto*g=grid(world);bounded&=balance(world,initial,initialAir)&&dry(world)&&dry(quiet)&&dry(level);auto p=world.Physics().GetTransform(world.RuntimeBody(body)).position;auto q=quiet.Physics().GetTransform(quiet.RuntimeBody(body)).position;auto l=level.Physics().GetTransform(level.RuntimeBody(body)).position;maxDx=std::max(maxDx,p.x-q.x);maxLevelDifference=std::max(maxLevelDifference,std::abs(p.x-l.x));maxFlow=std::max(maxFlow,g->Velocity({0,1,.6f}).x-grid(quiet)->Velocity({0,1,.6f}).x);if(i>=300){lateDx=std::max(lateDx,p.x-q.x);lateFlow=std::max(lateFlow,g->Velocity({0,1,.6f}).x-grid(quiet)->Velocity({0,1,.6f}).x);}if(i==299){addedAt300=g->AddedQuantity();removedAt300=g->RemovedQuantity();}glm::vec3 centre;maxImmersion=std::max(maxImmersion,g->ImmersedBox(JudasWater::ReadBox(world.Physics(),world.RuntimeBody(body),glm::vec3(.2f)),centre));
   if(i==299&&write){snapshot.project="slope";snapshot.scene="river";snapshot.content=std::string(64,'a');Check(WorldPersistence::Capture(world,snapshot.participants,error),"capture sloped river: "+error);}if(i==300&&write)first=sample(world);
  }
  auto*g=grid(world);std::cout<<"slope heights="<<a<<","<<b<<","<<c<<" maxDrivenMinusQuietX="<<maxDx<<" maxFlowDelta="<<maxFlow<<" lateDx="<<lateDx<<" lateFlow="<<lateFlow<<" laterReceipts="<<g->AddedQuantity()-addedAt300<<","<<g->RemovedQuantity()-removedAt300<<" maxLevelXDifference="<<maxLevelDifference<<" immersion="<<maxImmersion<<" initial="<<initial<<" final="<<g->Quantity()<<" added="<<g->AddedQuantity()<<" removed="<<g->RemovedQuantity()<<" held="<<state(world).value("held",-1.)<<'\n';
  Check(bounded&&healthy(world)&&healthy(quiet)&&healthy(level),"closed boundaries, water/air and health");Check(g->AddedQuantity()>1&&g->RemovedQuantity()>1&&maxDx>.01f&&maxFlow>.001f&&lateDx>.01f&&lateFlow>.001f&&g->AddedQuantity()-addedAt300>.1&&g->RemovedQuantity()-removedAt300>.1&&maxImmersion>.01f,"accepted finite flow moves immersed marker downstream versus slope quiet");
  if(write){snapshot.metadata=Json{{"initial",initial},{"initialAir",initialAir},{"first",first},{"end",sample(world)}}.dump();std::ofstream out(root/"slope.snapshot",std::ios::binary);out<<EncodeGameSnapshot(snapshot);Check(bool(out),"write cold snapshot");}quiet.Destroy();level.Destroy();
 }
 world.Destroy();resources.Shutdown();if(argc==1)fs::remove_all(root);std::cout<<"river slope failures="<<failures<<'\n';return failures?1:0;
}
