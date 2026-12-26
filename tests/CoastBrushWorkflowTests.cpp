#include "AssetDatabase.h"
#include "EngineHost.h"
#include "JobSystem.h"
#include "Project.h"
#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "ScriptSystem.h"
#include "Simulation.h"
#include "editor/EditorContext.h"
#include "editor/EditorDocument.h"
#include "editor/EditorPanels.h"
#include "editor/LakeBrush.h"
#include "fluid/GameWaterRuntime.h"
#include "fluid/GameWaterCoupling.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace fs=std::filesystem;
void require(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
int main(){
 fs::path root=fs::temp_directory_path()/("judas-coast-brush-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
 try {
  const auto sourceProject=fs::path(__FILE__).parent_path().parent_path()/"projects/terrain_coast_demo";
  fs::create_directories(root);fs::copy(sourceProject,root,fs::copy_options::recursive);
  std::string error;Project project;require(project.Load((root/"terrain_coast_demo.judasproj").string(),error),"load copy: "+error);
  AssetDatabase assets;assets.Scan(project.RootDir(),project.AssetsDir());
  EngineHost host;EditorDocument doc;require(doc.Load(project.StartupScenePath(),error),"open document: "+error);
  auto original=doc.GetScene().Find(3)->scripts;
  doc.BeginEdit();require(doc.GetScene().DestroyObject(3),"remove unlinked source water");doc.CommitEdit();
  require(doc.Save(error),"save blank brush start: "+error);
  EditorPanelState panels;EditorRequests requests;EditorContext ctx{doc,project,panels,requests,host,assets};
  LakeBrush::Draft draft;draft.terrain=1;draft.shape=LakeBrush::Draft::Coastline;draft.mode=LakeBrush::Draft::Mode::Advanced;
  draft.edge=2;draft.level=.8f;draft.depth=.8f;draft.bank=5.5f;draft.cell=.4f;draft.points={{2,-4},{2,4}};
  require(LakeBrush::Apply(draft,ctx,error),"create coast using Water Brush Apply: "+error);
  const auto id=draft.water;const auto first=draft.revision;
  require(id&&fs::exists(root/"Authoring/Lakes"/(first+".lake")),"create wrote editable brush recipe");
  require(doc.Save(error),"save created coast: "+error);
  EditorDocument reopened;require(reopened.Load(project.StartupScenePath(),error),"reopen saved created coast: "+error);
  reopened.Select(id);EditorContext reopenedCtx{reopened,project,panels,requests,host,assets};LakeBrush::Draft edit;
  require(LakeBrush::Load(edit,reopenedCtx,error),"reopen brush controls: "+error);
  require(edit.water==id&&edit.revision==first&&edit.points.size()==2&&edit.edge==2&&edit.mode==LakeBrush::Draft::Mode::Advanced,"created controls and identity round-trip");
  edit.points[0].x=1.8f;edit.points[1].x=1.8f;
  require(LakeBrush::Apply(edit,reopenedCtx,error),"modify saved brush coastline: "+error);
  require(edit.water==id&&edit.revision!=first&&fs::exists(root/"Authoring/Lakes"/(edit.revision+".lake")),"modify installs new revision and retains water identity");
  reopened.BeginEdit();reopened.GetScene().Find(id)->scripts=original;reopened.CommitEdit();
  require(reopened.Save(error),"save modified coast with controller: "+error);
  EditorDocument finalDoc;require(finalDoc.Load(project.StartupScenePath(),error),"reopen modified scene: "+error);
  finalDoc.Select(id);EditorContext finalCtx{finalDoc,project,panels,requests,host,assets};LakeBrush::Draft restored;
  require(LakeBrush::Load(restored,finalCtx,error),"reopen modified brush controls: "+error);
  require(restored.water==id&&restored.revision==edit.revision&&std::abs(restored.points[0].x-1.8f)<1e-5f,"modified controls survive save/reopen");
  // Build exactly the saved scene, with the generated Terrain V2 asset and attached original controller.
  assets.Scan(project.RootDir(),project.AssetsDir());JobSystem jobs(2);ResourceManager resources(nullptr,&assets,&jobs);
  RuntimeWorld world;world.ConfigureProject(project.Settings());require(world.Build(finalDoc.GetScene(),&resources,error),"Play saved brush-authored scene: "+error);
  auto *grid=world.GridWater()->Find(id);require(grid,"brush grid initialized");
  RuntimeWorld control;control.ConfigureProject(project.Settings());require(control.Build(finalDoc.GetScene(),&resources,error),"build undriven brush coast: "+error);
  auto *still=control.GridWater()->Find(id);require(still,"control grid initialized");
  InputSystem input,other;require(input.SetMap(project.Settings().input,error)&&other.SetMap(project.Settings().input,error),"project controls");
  auto wet=[&](){unsigned mask=0;for(int i=0;i<12;i++){float x=-2.4f+i*.4f;float y=.8f-.8f*(1.8f-x)/5.5f+.07f;
   if(grid->WetPoint({x,y,1.4f}))mask|=1u<<i;}return mask;};
  auto air=[&](){double a=grid->ExteriorAirMass();for(const auto& c:grid->Cells())a+=c.airMass;return a;};
  double initial=grid->Quantity(),airInitial=air(),highAdded=0,highRemoved=0;unsigned high=0,low=0,highClear=0,lowClear=0;float maxImmersion=0,minImmersion=1,maxSpeed=0,bodyDifference=0;int contacts=0;int firstRise[3]={-1,-1,-1};const int columns[3]={7,10,12};bool bounded=true,balanced=true,airBalanced=true;
  for(int i=0;i<1200;i++){
   input.BeginFrame();input.SetPhysical("key:1",i==0);input.SetPhysical("key:W",i==60);input.SetPhysical("key:2",i==180);input.BeginFixedStep();StepAuthoritativeWorld(world,input,1.f/60);
   other.BeginFrame();other.SetPhysical("key:1",i==0);other.SetPhysical("key:W",i==0);other.SetPhysical("key:2",i==180);other.BeginFixedStep();StepAuthoritativeWorld(control,other,1.f/60);
   auto position=world.Physics().GetTransform(world.RuntimeBody(4)).position;
   bodyDifference=std::max(bodyDifference,glm::length(position-control.Physics().GetTransform(control.RuntimeBody(4)).position));
   for(int j=0;j<3&&i<180;j++){float a=0,b=0;if(grid->Surface(columns[j],13,a)&&still->Surface(columns[j],13,b)&&firstRise[j]<0&&a-b>.002f)firstRise[j]=i;}
   glm::vec3 center;const float v=grid->ImmersedBox(JudasWater::ReadBox(world.Physics(),world.RuntimeBody(4),glm::vec3(.2f)),center);
   if(i<180)maxImmersion=std::max(maxImmersion,v);else minImmersion=std::min(minImmersion,v);
   maxSpeed=std::max(maxSpeed,glm::length(world.Physics().GetLinearVelocity(world.RuntimeBody(4))));
   std::vector<PhysicsWorld::BodyContactSample> rows;require(world.Physics().ReadBodyContactSample(world.RuntimeBody(4),rows),"float contacts readable");for(const auto& c:rows)if(world.LiveTerrain().OwnerOf(c.other)==1)++contacts;
   for(const auto& cell:grid->Cells())bounded&=cell.water>=-1e-10&&cell.water<=cell.capacity+1e-10&&cell.airMass>=0&&cell.displaced>=0;
   balanced&=std::abs(grid->Quantity()-(initial+grid->AddedQuantity()-grid->RemovedQuantity()))<1e-6;
   airBalanced&=std::abs(air()-airInitial)<1e-6*std::max(1.,std::abs(airInitial));
   auto clear=[&](){unsigned mask=0;for(int j=0;j<12;j++){float x=-2.4f+j*.4f,y=.8f-.8f*(1.8f-x)/5.5f+.07f;
    if(glm::length(glm::vec3(x,y,1.4f)-position)>.347f)mask|=1u<<j;}return mask;};
   if(i==179){high=wet();highClear=clear();highAdded=grid->AddedQuantity();highRemoved=grid->RemovedQuantity();}if(i==1199){low=wet();lowClear=clear();}
  }
  std::cout<<"brush workflow initial="<<initial<<" addedHigh="<<highAdded<<" removedHigh="<<highRemoved<<" finalAdded="<<grid->AddedQuantity()<<" finalRemoved="<<grid->RemovedQuantity()<<" final="<<grid->Quantity()<<" wetHigh="<<high<<" wetLow="<<low<<" immersionMax="<<maxImmersion<<" immersionMin="<<minImmersion<<" bodySpeed="<<maxSpeed<<" terrainContacts="<<contacts<<" waveBodyDifference="<<bodyDifference<<" firstRise="<<firstRise[0]<<","<<firstRise[1]<<","<<firstRise[2]<<'\n';
  require(bounded&&balanced&&airBalanced,"physical water and air accounting");
  require(highAdded>.01&&grid->RemovedQuantity()>highRemoved+.01,"high and low requests exchange actual water");
  require((high&~low&highClear&lowClear)!=0,"shoreline wet points recede on modified native terrain");
  require(maxImmersion>.01f&&minImmersion<maxImmersion-.005f&&maxSpeed>.01f&&contacts>0,"dynamic body reacts and contacts modified terrain");
  require(bodyDifference>.01f&&firstRise[0]>=0&&firstRise[1]>firstRise[0],"wave travels shoreward and changes body versus undriven control");
  require(world.Scripts()&&world.Scripts()->Diagnostics().empty()&&world.GridWater()->Error().empty()&&control.Scripts()&&control.Scripts()->Diagnostics().empty()&&control.GridWater()->Error().empty(),"Play scripting and grids remain healthy");
  control.Destroy();world.Destroy();resources.Shutdown();fs::remove_all(root);std::cout<<"Water Brush create/modify/save/reopen/Play passed\n";return 0;
 }catch(const std::exception& e){std::cerr<<"FAIL Water Brush workflow: "<<e.what()<<"\nArtifacts retained: "<<root<<'\n';return 1;}
}
