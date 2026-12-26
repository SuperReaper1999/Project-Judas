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
#include "editor/BrushGrid.h"
#include "editor/CoastBrush.h"
#include "fluid/GameWaterRuntime.h"
#include "fluid/GameWaterCoupling.h"
#include "terrain/TerrainAsset.h"
#include "terrain/TerrainSource.h"
#include "../third_party/nlohmann/json.hpp"
#include <algorithm>
#include <cmath>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
using Json=nlohmann::json;
int failures=0;
void check(bool ok,const std::string& what){if(!ok){++failures;std::cerr<<"FAIL terrain coast: "<<what<<'\n';}}
int main(int argc,char**argv){
 namespace fs=std::filesystem;
 if(argc!=1&&argc!=3){std::cerr<<"usage: judas_terrain_coast_example_tests [--write|--read DIR]\n";return 2;}
 const std::string mode=argc==1?"--write":argv[1];if(mode!="--write"&&mode!="--read")return 2;
 const auto projectFile=fs::path(__FILE__).parent_path().parent_path()/"projects/terrain_coast_demo/terrain_coast_demo.judasproj";
 const auto folder=argc==1?fs::temp_directory_path()/("judas-terrain-coast-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())):fs::absolute(argv[2]);fs::create_directories(folder);
 std::string error;Project project;check(project.Load(projectFile.string(),error),"load actual project: "+error);
 AssetDatabase assets;assets.Scan(project.RootDir(),project.AssetsDir());check(assets.Problems().empty(),"registered project assets");
 Scene authored;check(LoadSceneFromFile(project.StartupScenePath(),authored,error),"load actual project scene: "+error);
 if(failures)return 1;
 // Replay the exact brush algorithms and compare their outputs with the authored native asset and grid.
 TerrainV2::Source actual;check(TerrainV2::LoadAsset((fs::path(project.AssetsDir())/"terrain/coast.judasterrain").string(),actual,error),"native terrain asset: "+error);
 auto source=TerrainV2::Create(17,17,.5f);source.bottom=-4;source.top=4;
 std::fill(source.heights.begin(),source.heights.end(),1.2f);
 LakeBrush::Draft d;d.shape=LakeBrush::Draft::Coastline;d.mode=LakeBrush::Draft::Mode::Advanced;
 d.edge=2;d.level=.8f;d.depth=.8f;d.bank=5.5f;d.cell=.4f;d.points={{2,-4},{2,4}};
 BasicWaterSettings style;std::vector<LakeBrush::Reach> reaches;SceneFluidVolumeComponent grid;glm::vec3 location;
 bool brush=LakeBrush::Coast(d,{0,0,0},source,style,reaches,error)&&LakeBrush::BuildGrid(d,reaches,Scene{},grid,location,error);
 check(brush,"actual coastline brush algorithms: "+error);
 bool same=source.heights.size()==actual.heights.size();
 if(same)for(size_t i=0;i<source.heights.size();++i)same&=std::abs(source.heights[i]-actual.heights[i])<1e-5;
 auto*owner=authored.Find(3);check(owner&&owner->fluidVolume,"water owner exists");if(!owner||!owner->fluidVolume)return 1;
 const auto&f=*owner->fluidVolume;
 check(same&&grid.countX==f.countX&&grid.countY==f.countY&&grid.countZ==f.countZ&&grid.seaEdge==f.seaEdge&&grid.fillOutline==f.fillOutline&&glm::length(location-owner->transform.position)<1e-5,
       "native slope and grid match Water Brush coastline output");
 JobSystem jobs(2);ResourceManager resources(nullptr,&assets,&jobs);
 RuntimeWorld world;world.ConfigureProject(project.Settings());GameSnapshot snapshot;
 if(mode=="--read"){
  std::ifstream in(folder/"coast.snapshot",std::ios::binary);std::string bytes{std::istreambuf_iterator<char>(in),{}};Scene saved;
  check(DecodeGameSnapshot(bytes,snapshot,error)&&WorldPersistence::SceneFrom(snapshot.participants,saved,error)&&world.Build(saved,&resources,error,nullptr,nullptr,true)&&WorldPersistence::Prepare(world,error)&&WorldPersistence::Restore(world,snapshot.participants,error),"cold process world restore: "+error);
 }else check(world.Build(authored,&resources,error),"build actual project: "+error);
 if(failures)return 1;
 InputSystem input;check(input.SetMap(project.Settings().input,error),"project input map");
 auto tick=[&](int i){input.BeginFrame();input.SetPhysical("key:1",i==0);input.SetPhysical("key:2",i==180);input.SetPhysical("key:W",i==60);input.BeginFixedStep();StepAuthoritativeWorld(world,input,1.f/60);};
 auto*g=world.GridWater()->Find(3);check(g!=nullptr,"grid initialized");if(!g)return 1;
 auto pos=[&](){return world.Physics().GetTransform(world.RuntimeBody(4)).position;};
 auto wet=[&](){unsigned mask=0;for(int i=0;i<12;i++){float x=-2.4f+i*.4f;if(g->WetPoint({x,.5f+.8f/5.5f*x+.06f,1.4f}))mask|=1u<<i;}return mask;};
 auto air=[&](){double a=g->ExteriorAirMass();for(const auto&c:g->Cells())a+=c.airMass;return a;};
 auto state=[&](){auto states=world.Scripts()->Capture();return states.empty()?Json::object():Json::parse(states.front().json);};
 auto surface=[&](int col){float h=0;return g->Surface(col,13,h)?h:-1.f;};
 auto sample=[&](){auto p=pos();return Json{{"h7",surface(7)},{"h10",surface(10)},{"h12",surface(12)},{"x",p.x},{"y",p.y},{"z",p.z},{"wet",wet()},{"quantity",g->Quantity()},{"added",g->AddedQuantity()},{"removed",g->RemovedQuantity()},{"air",air()},{"state",state()}};};
 auto match=[&](const Json& j){auto s=sample();for(auto key:{"h7","h10","h12","x","y","z","quantity","added","removed","air"})if(std::abs(s[key].get<double>()-j[key].get<double>())>1e-4)return false;return s["wet"]==j["wet"]&&s["state"]==j["state"];};
 if(mode=="--read"){
  float level=0,max=0;bool controlled=false;
  check(world.GridWater()->SeaLevel(3,level,controlled,max)&&controlled&&std::abs(level-1.1f)<1e-6,"high level persisted");
  for(int i=30;i<1200;i++){tick(i);if(i==74)check(match(Json::parse(snapshot.metadata)["high"]),"cold continuation matches high water and script phase");}
  check(match(Json::parse(snapshot.metadata)["low"]),"cold continuation matches low water and signed receipts");
 }else{
  RuntimeWorld control;control.ConfigureProject(project.Settings());check(control.Build(authored,&resources,error),"build undriven native terrain control: "+error);
  InputSystem other;check(other.SetMap(project.Settings().input,error),"control input map");
  double initial=g->Quantity(),initialAir=air(),highAdded=0,highRemoved=0;bool balanced=true,bounded=true,airBalanced=true;unsigned hi=0,lo=0,hiClear=0,loClear=0;float highImmersion=0,lowImmersion=1,maxSpeed=0,bodyDifference=0;int terrainContacts=0;Json high;
  const int columns[]={4,7,10,12};float peak[4]={};int first[4]={-1,-1,-1,-1};
  for(int i=0;i<1200;i++){
   tick(i);
   other.BeginFrame();other.SetPhysical("key:1",i==0);other.SetPhysical("key:2",i==180);other.SetPhysical("key:W",i==0);other.BeginFixedStep();StepAuthoritativeWorld(control,other,1.f/60);
   auto *reference=control.GridWater()->Find(3);
   for(int j=0;j<4&&i<180;++j){float a=0,b=0;if(g->Surface(columns[j],13,a)&&reference->Surface(columns[j],13,b)){
    const float delta=a-b;peak[j]=std::max(peak[j],std::abs(delta));if(first[j]<0&&delta>.002f)first[j]=i;}}
   bodyDifference=std::max(bodyDifference,glm::length(pos()-control.Physics().GetTransform(control.RuntimeBody(4)).position));
   std::vector<PhysicsWorld::BodyContactSample> contacts;
   check(world.Physics().ReadBodyContactSample(world.RuntimeBody(4),contacts),"float contact query");
   for(const auto&c:contacts)if(world.LiveTerrain().OwnerOf(c.other)==1)++terrainContacts;
   glm::vec3 centre;float immersed=g->ImmersedBox(JudasWater::ReadBox(world.Physics(),world.RuntimeBody(4),glm::vec3(.2f)),centre);
   if(i<180)highImmersion=std::max(highImmersion,immersed);else lowImmersion=std::min(lowImmersion,immersed);
   maxSpeed=std::max(maxSpeed,glm::length(world.Physics().GetLinearVelocity(world.RuntimeBody(4))));
   balanced&=std::abs(g->Quantity()-(initial+g->AddedQuantity()-g->RemovedQuantity()))<1e-6;
   airBalanced&=std::abs(air()-initialAir)<1e-6*std::max(1.,std::abs(initialAir));
   for(const auto&c:g->Cells())bounded&=c.water>=-1e-10&&c.water<=c.capacity+1e-10&&c.airMass>=0&&c.displaced>=0;
   if(i==29){snapshot.project="terrain-coast";snapshot.scene="coast";snapshot.content=std::string(64,'a');check(WorldPersistence::Capture(world,snapshot.participants,error),"capture native terrain and water: "+error);}
   if(i==74)high=sample();
   auto clear=[&](){unsigned mask=0;const auto p=pos();for(int j=0;j<12;j++){float x=-2.4f+j*.4f;
    if(glm::length(glm::vec3(x,.5f+.8f/5.5f*x+.06f,1.4f)-p)>.347f)mask|=1u<<j;}return mask;};
   if(i==179){hi=wet();hiClear=clear();highAdded=g->AddedQuantity();highRemoved=g->RemovedQuantity();}
   if(i==1199){lo=wet();loClear=clear();}
  }
  snapshot.metadata=Json{{"high",high},{"low",sample()}}.dump();std::ofstream out(folder/"coast.snapshot",std::ios::binary);out<<EncodeGameSnapshot(snapshot);check(bool(out),"write cold snapshot");
  std::cout<<"terrain coast initial="<<initial<<" highAdded="<<highAdded<<" highRemoved="<<highRemoved<<" finalAdded="<<g->AddedQuantity()<<" finalRemoved="<<g->RemovedQuantity()<<" quantity="<<g->Quantity()<<" wetHigh="<<hi<<" wetLow="<<lo<<" immersionHigh="<<highImmersion<<" immersionLow="<<lowImmersion<<" speed="<<maxSpeed<<" waveBodyDifference="<<bodyDifference<<" terrainContacts="<<terrainContacts<<'\n';
  for(int j=0;j<4;++j)std::cout<<"terrain wave column="<<columns[j]<<" peak="<<peak[j]<<" firstRise="<<first[j]<<'\n';
  check(balanced&&bounded&&airBalanced,"bounded water and air ledger every step");
  check(highAdded>.01&&g->RemovedQuantity()>highRemoved+.01,"high/low signed water receipts");
  check((hi&~lo&hiClear&loClear)!=0,"real shoreline wet witnesses recede outside float bounds");
  check(highImmersion>.01&&lowImmersion<highImmersion-.005&&maxSpeed>.01&&terrainContacts>0,"dynamic body changes immersion, moves and contacts native terrain");
  check(bodyDifference>.01,"wave changes the floating body relative to undriven control");
  check(first[1]>=0&&first[2]>first[1]&&first[3]>first[2],"positive physical surface disturbance travels shoreward on native terrain");
  check(control.Scripts()&&control.Scripts()->Diagnostics().empty()&&control.GridWater()->Error().empty(),"undriven control healthy");control.Destroy();
 }
 check(world.Scripts()&&world.Scripts()->Diagnostics().empty()&&world.GridWater()->Error().empty(),"actual JudasJS and water runtime remain healthy");
 if(world.Scripts())for(const auto&d:world.Scripts()->Diagnostics())std::cerr<<d.message<<'\n';
 world.Destroy();resources.Shutdown();if(argc==1)fs::remove_all(folder);std::cout<<"terrain coast failures="<<failures<<'\n';return failures?1:0;
}
