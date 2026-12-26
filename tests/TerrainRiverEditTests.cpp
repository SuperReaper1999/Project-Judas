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
#include "terrain/TerrainBrush.h"
#include "terrain/TerrainSamples.h"
#include "terrain/TerrainSolid.h"
#include "../third_party/nlohmann/json.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
namespace fs=std::filesystem;using Json=nlohmann::json;
int failures=0;
void Check(bool ok,const std::string& message){if(!ok){++failures;std::cerr<<"FAIL river edit: "<<message<<'\n';}}
int main(int argc,char**argv){
 const std::string mode=argc==3?argv[1]:"local";const bool write=mode=="--edit-write",read=mode=="--edit-read";
 if(argc!=1&&!(argc==3&&(write||read))){std::cerr<<"usage: judas_terrain_river_edit_tests [--edit-write DIR | --edit-read DIR]\n";return 2;}
 const auto root=argc==3?fs::absolute(argv[2]):fs::temp_directory_path()/("judas-river-edit-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));fs::create_directories(root);
 const auto file=fs::path(__FILE__).parent_path().parent_path()/"projects/terrain_river_demo/terrain_river_demo.judasproj";
 Project project;std::string error;Check(project.Load(file.string(),error),"load project: "+error);
 AssetDatabase assets;assets.Scan(project.RootDir(),project.AssetsDir());Scene scene;Check(LoadSceneFromFile(project.StartupScenePath(),scene,error),"load scene: "+error);if(failures)return 1;
 EntityId water=0,body=0;for(const auto&o:scene.Objects()){if(o.fluidVolume)water=o.id;if(o.name=="Floating marker")body=o.id;}Check(water&&body,"grid and float are present");if(!water||!body)return 1;
 JobSystem jobs(2);ResourceManager resources(nullptr,&assets,&jobs);RuntimeWorld world;world.ConfigureProject(project.Settings());GameSnapshot snapshot;bool built=false;
 if(read){std::ifstream in(root/"river-edit.snapshot",std::ios::binary);std::string bytes{std::istreambuf_iterator<char>(in),{}};Scene saved;
  built=DecodeGameSnapshot(bytes,snapshot,error)&&WorldPersistence::SceneFrom(snapshot.participants,saved,error)&&world.Build(saved,&resources,error,nullptr,nullptr,true)&&WorldPersistence::Prepare(world,error)&&WorldPersistence::Restore(world,snapshot.participants,error);
 }else built=world.Build(scene,&resources,error);
 Check(built,"build/restore authored river: "+error);if(!built)return 1;
 InputSystem input;Check(input.SetMap(project.Settings().input,error),"project controls");
 auto tick=[&](RuntimeWorld&w,InputSystem&in,const char* key){w.AdvanceRuntimeTerrain();in.BeginFrame();for(auto k:{"key:R","key:L","key:P"})in.SetPhysical(k,key&&std::string(k)==key);in.BeginFixedStep();StepAuthoritativeWorld(w,in,1.f/60);};
 auto grid=[&](RuntimeWorld&w){return w.GridWater()->Find(water);};
 auto capacity=[&](RuntimeWorld&w){double value=0;for(const auto&c:grid(w)->Cells())value+=c.staticCapacity;return value;};
 auto displacement=[&](RuntimeWorld&w){double value=0;for(const auto&c:grid(w)->Cells())value+=c.displaced;return value;};
 auto air=[&](RuntimeWorld&w){double value=grid(w)->ExteriorAirMass();for(const auto&c:grid(w)->Cells())value+=c.airMass;return value;};
 auto terrain=[&](RuntimeWorld&w){auto values=w.LiveTerrain().Solids({-5,0,-2},{5,2,2});if(values.size()!=1)throw std::runtime_error("expected one terrain source");return values.front();};
 auto weight=[&](RuntimeWorld&w){auto s=terrain(w).source;return TerrainV2::WeightSample(*s,16*33+16).y;};
 auto hit=[&](RuntimeWorld&w){auto h=w.Physics().Raycast({0,3,0},{0,-1,0},6);return h.hit&&w.LiveTerrain().OwnerOf(h.body)==1?h.point.y:-99.f;};
 auto state=[&](RuntimeWorld&w){auto entries=w.Scripts()->Capture();return entries.empty()?Json::object():Json::parse(entries.front().json);};
 auto sample=[&](RuntimeWorld&w){auto*g=grid(w);auto p=w.Physics().GetTransform(w.RuntimeBody(body));auto v=w.Physics().GetLinearVelocity(w.RuntimeBody(body));auto omega=w.Physics().GetAngularVelocity(w.RuntimeBody(body));
  return Json{{"height",hit(w)},{"capacity",capacity(w)},{"displaced",displacement(w)},{"wet",g->WetPoint({0,.2f,0})},{"weight",weight(w)},
    {"quantity",g->Quantity()},{"added",g->AddedQuantity()},{"removed",g->RemovedQuantity()},{"air",air(w)},
    {"x",p.position.x},{"y",p.position.y},{"z",p.position.z},{"qw",p.rotation.w},{"qx",p.rotation.x},{"qy",p.rotation.y},{"qz",p.rotation.z},
    {"vx",v.x},{"vy",v.y},{"vz",v.z},{"wx",omega.x},{"wy",omega.y},{"wz",omega.z},{"script",state(w)}};};
 auto same=[&](RuntimeWorld&w,const Json&expected){const auto actual=sample(w);bool ok=true;for(auto it=expected.begin();it!=expected.end();++it){
   if(it.value().is_number()){if(std::abs(actual[it.key()].get<double>()-it.value().get<double>())>1e-5){std::cerr<<"mismatch "<<it.key()<<" expected="<<it.value()<<" got="<<actual[it.key()]<<'\n';ok=false;}}
   else if(actual[it.key()]!=it.value()){std::cerr<<"mismatch "<<it.key()<<" expected="<<it.value()<<" got="<<actual[it.key()]<<'\n';ok=false;}}
  return ok;};
 auto balance=[&](RuntimeWorld&w,double initial,double initialAir){const auto st=state(w);if(!st.contains("held"))return false;const double held=st["held"].get<double>();auto*g=grid(w);
  bool ok=held>=-1e-9&&held<=.5+1e-9&&std::abs(g->Quantity()+held-initial-.25)<1e-6&&std::abs(held-.25-g->RemovedQuantity()+g->AddedQuantity())<1e-6&&std::abs(air(w)-initialAir)<1e-6*std::max(1.,std::abs(initialAir));
  for(const auto&c:g->Cells())ok&=c.water>=-1e-10&&c.water<=c.capacity+1e-10&&c.displaced>=0&&c.airMass>=0;
  return ok;};
 auto healthy=[&](RuntimeWorld&w){if(w.Scripts())for(const auto&d:w.Scripts()->Diagnostics())std::cerr<<d.message<<'\n';return w.GridWater()&&w.GridWater()->Error().empty()&&w.Scripts()&&w.Scripts()->Diagnostics().empty();};
 auto wait=[&](RuntimeWorld&w){std::string why;const bool ok=w.LiveTerrain().Wait(1,why);Check(ok,"terrain publication: "+why);return ok;};
 auto lower=[&](RuntimeWorld&w,InputSystem&in){const auto old=hit(w); const auto before=capacity(w); const auto bakes=w.GridWater()->Stats(water).geometryBakes;
  tick(w,in,"key:L");Check(w.LiveTerrain().Status(1)->busy&&std::abs(hit(w)-old)<1e-4&&std::abs(capacity(w)-before)<1e-6,"lower edit keeps old collision and water until publication");
  Check(wait(w),"lower completes");Check(hit(w)<old-.45f&&std::abs(capacity(w)-before)<1e-6,"lowered collider publishes before next water rebake");
  tick(w,in,nullptr);Check(w.GridWater()->Stats(water).geometryBakes==bakes+1&&capacity(w)>before+.05,"water reopens capacity on first step after lowered terrain");};
 if(read){const auto expected=Json::parse(snapshot.metadata);const double initial=expected["initial"],initialAir=expected["initialAir"];bool balanced=true;
  Check(std::abs(hit(world)-expected["savedHeight"].get<double>())<1e-4&&std::abs(capacity(world)-expected["savedCapacity"].get<double>())<1e-5,"raised terrain collision and water capacity restore before stepping");
  for(int i=64;i<160;i++){
   if(i==91){lower(world,input);balanced&=balance(world,initial,initialAir);i++;}
   else tick(world,input,nullptr);
   balanced&=balance(world,initial,initialAir);
   if(i==64)Check(same(world,expected["first"]),"cold first flow step matches");
   if(i==120)Check(same(world,expected["afterLower"]),"cold lower and release match uninterrupted run");
  }
  Check(balanced&&same(world,expected["end"])&&healthy(world),"cold terrain, receipts, body and flow continue from saved state");
 }else{
  RuntimeWorld quiet;quiet.ConfigureProject(project.Settings());Check(quiet.Build(scene,&resources,error),"build no-edit control: "+error);InputSystem other;Check(other.SetMap(project.Settings().input,error),"control inputs");
  const double initial=grid(world)->Quantity(),initialAir=air(world);bool balanced=true;for(int i=0;i<60;i++){tick(world,input,nullptr);tick(quiet,other,nullptr);balanced&=balance(world,initial,initialAir);}
  auto bakes=world.GridWater()->Stats(water).geometryBakes;const auto baseHeight=hit(world); const auto baseCap=capacity(world); const auto baseDisp=displacement(world);const auto baseSolid=terrain(world);
  Check(baseHeight>-.05&&baseHeight<.05&&grid(world)->WetPoint({0,.2f,0}),"riverbed starts submerged at centre");
  TerrainV2::SurfaceBrush invalid;invalid.radius=.1f;invalid.strength=.5f;
  Check(!world.LiveTerrain().Surface(1,{0,0,0},invalid,error)&&!world.LiveTerrain().Status(1)->busy,"invalid small radius is refused before publication");
  Check(std::abs(hit(world)-baseHeight)<1e-4&&std::abs(capacity(world)-baseCap)<1e-6&&world.GridWater()->Stats(water).geometryBakes==bakes,"refusal leaves terrain and grid untouched");
  const double addedBefore=grid(world)->AddedQuantity(),removedBefore=grid(world)->RemovedQuantity();
  tick(world,input,"key:R");tick(quiet,other,nullptr);balanced&=balance(world,initial,initialAir);
  Check(world.LiveTerrain().Status(1)->busy&&std::abs(hit(world)-baseHeight)<1e-4&&std::abs(capacity(world)-baseCap)<1e-6&&terrain(world).SameGeometry(baseSolid),"queued raise retains old terrain and water");
  TerrainV2::SurfaceBrush pending;pending.radius=1.4f;pending.strength=.6f;
  Check(!world.LiveTerrain().Surface(1,{0,0,0},pending,error)&&error.find("pending")!=std::string::npos,"second edit is refused while terrain is busy");
  Check(wait(world),"raise completes");const auto raisedHeight=hit(world);
  Check(raisedHeight>baseHeight+.45f&&std::abs(capacity(world)-baseCap)<1e-6,"raised collider publishes before water rebake");
  tick(world,input,nullptr);tick(quiet,other,nullptr);balanced&=balance(world,initial,initialAir);
  const auto raisedCap=capacity(world),raisedDisp=displacement(world);Check(world.GridWater()->Stats(water).geometryBakes==bakes+1&&raisedCap<baseCap-.05&&!grid(world)->WetPoint({0,.2f,0})&&grid(quiet)->WetPoint({0,.2f,0}),"raised bed rebakes capacity and blocks a previously wet witness");
  Check(raisedDisp>baseDisp+.1,"raising stores displaced water rather than deleting it");
  auto physicalBeforePaint=terrain(world);auto waterBakes=world.GridWater()->Stats(water).geometryBakes;
  tick(world,input,"key:P");tick(quiet,other,nullptr);balanced&=balance(world,initial,initialAir);Check(world.LiveTerrain().Status(1)->busy,"paint queued");
  Check(wait(world),"paint completes");tick(world,input,nullptr);tick(quiet,other,nullptr);balanced&=balance(world,initial,initialAir);
  Check(weight(world)>.9f&&terrain(world).SameGeometry(physicalBeforePaint)&&std::abs(hit(world)-raisedHeight)<1e-4&&world.GridWater()->Stats(water).geometryBakes==waterBakes,"paint updates material without collision or water rebake");
  Check(state(world).value("editCount",0)==2&&grid(world)->AddedQuantity()>addedBefore&&grid(world)->RemovedQuantity()>removedBefore,"actual script edits run while pump exchanges water");
  const auto savedHeight=hit(world);const auto savedCap=capacity(world);Json first,afterLower;
  if(write){snapshot.project="river-edit";snapshot.scene="river";snapshot.content=std::string(64,'a');Check(WorldPersistence::Capture(world,snapshot.participants,error),"capture raised and painted river: "+error);}
  for(int i=64;i<160;i++){
   if(i==91){lower(world,input);tick(quiet,other,nullptr);tick(quiet,other,nullptr);balanced&=balance(world,initial,initialAir);i++;}
   else{tick(world,input,nullptr);tick(quiet,other,nullptr);}
   balanced&=balance(world,initial,initialAir);
   if(i==64&&write)first=sample(world);
   if(i==120){if(write)afterLower=sample(world);Check(grid(world)->WetPoint({0,.2f,0}),"lowering bed releases previously blocked wet witness");}
  }
  if(write){snapshot.metadata=Json{{"initial",initial},{"initialAir",initialAir},{"savedHeight",savedHeight},{"savedCapacity",savedCap},{"first",first},{"afterLower",afterLower},{"end",sample(world)}}.dump();std::ofstream out(root/"river-edit.snapshot",std::ios::binary);out<<EncodeGameSnapshot(snapshot);Check(bool(out),"write cold snapshot");}
  std::cout<<"river edit height="<<baseHeight<<"/"<<raisedHeight<<"/"<<hit(world)<<" cap="<<baseCap<<"/"<<raisedCap<<"/"<<capacity(world)<<" displaced="<<baseDisp<<"/"<<raisedDisp<<"/"<<displacement(world)<<" paint="<<weight(world)<<" added="<<grid(world)->AddedQuantity()<<" removed="<<grid(world)->RemovedQuantity()<<" held="<<state(world).value("held",-1.)<<" bakes="<<bakes<<"/"<<world.GridWater()->Stats(water).geometryBakes<<'\n';
  Check(balanced&&healthy(world)&&healthy(quiet),"active flow, finite water and air remain bounded throughout edits");
  Check(std::abs(capacity(world)-baseCap)<.02&&state(world).value("editCount",0)==3,"lowering restores bed capacity and all script edits complete");
  Check(displacement(world)<raisedDisp-.1,"lowering releases stored displaced water");quiet.Destroy();
 }
 world.Destroy();resources.Shutdown();if(argc==1)fs::remove_all(root);std::cout<<"river edit failures="<<failures<<'\n';return failures?1:0;
}
