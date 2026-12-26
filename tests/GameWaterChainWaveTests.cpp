#include "AssetDatabase.h"
#include "Project.h"
#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "SaveStorage.h"
#include "ScriptSystem.h"
#include "Simulation.h"
#include "WorldPersistence.h"
#include "fluid/GameWaterRuntime.h"
#include "fluid/GameWaterCoupling.h"
#include "../third_party/nlohmann/json.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
namespace fs=std::filesystem;
using Json=nlohmann::json;
int failures=0;
void Check(bool ok,const std::string& message){if(!ok){++failures;std::cerr<<"FAIL chain wave: "<<message<<'\n';}}
Scene Chain(const AssetId& script,const char* mode){
 Scene scene;auto& gravity=scene.CreateObject("Gravity");gravity.gravity=SceneGravityComponent{};
 gravity.gravity->kind=SceneGravityKind::Uniform;gravity.gravity->regionRadius=10000;
 auto& body=scene.CreateObject("Float");body.transform.position={3.4f,1.3f,-.7f};body.body=SceneBodyComponent{};
 body.body->motion=SceneBodyMotion::Dynamic;body.body->halfExtents=glm::vec3(.2f);body.body->mass=32;
 for(int i=0;i<3;i++){
  auto& owner=scene.CreateObject(i==0?"West":i==1?"Centre":"East");owner.transform.position={float(4*(i-1)),0,0};
  auto& f=owner.fluidVolume.emplace();f.spacing=.4f;f.countX=10;f.countY=8;f.countZ=6;f.fillHeight=1.2f;
  f.finiteFaces=i==0?1:i==1?3:2;
  if(!i)owner.scripts.push_back({1,script,true,std::string("{\"kind\":\"")+mode+"\"}"});
 }
 return scene;
}
EntityId Id(const Scene& scene,const char* name){for(const auto&o:scene.Objects())if(o.name==name)return o.id;return 0;}
int main(int argc,char**argv){
 const std::string mode=argc==3?argv[1]:"local";const bool read=mode=="--chain-read",write=mode=="--chain-write";
 if(argc!=1&&!(argc==3&&(read||write))){std::cerr<<"usage: judas_game_water_chain_wave_tests [--chain-write DIR | --chain-read DIR]\n";return 2;}
 const auto root=argc==3?fs::absolute(argv[2]):fs::temp_directory_path()/("judas-chain-wave-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
 fs::create_directories(root/"Assets");const auto path=root/"Assets/chain.js";
 if(!read){std::ofstream file(path);file<<R"JS(import {world} from 'judas';
export const properties={kind:{type:'string',default:'quiet'}};
export default class {
 constructor({entity,properties}){this.entity=entity;this.kind=properties.kind;this.state={phase:0,steps:0,accepted:0};}
 fixedUpdate(dt){const w=this.entity.gridWater;this.state.lastPhase=this.state.phase;
  if(this.kind==='wave'&&this.state.steps<120&&w.driveWave({x:-5.2,y:1,z:0},{x:12000,y:0,z:0},1,this.state.phase,dt,.7))this.state.accepted++;
  if(this.kind==='pulse'&&this.state.steps===0&&w.impulse({x:-5.2,y:1,z:0},{x:12000/Math.PI,y:0,z:0},.7))this.state.accepted++;
  this.state.phase=(this.state.phase+dt)%1;this.state.steps++;
 }
})JS";}
 AssetDatabase assets;assets.Scan(root.string(),(root/"Assets").string());AssetRecord script;std::string error;
 if(read){auto*found=assets.FindByRelativePath("Assets/chain.js");Check(found!=nullptr,"cold script is rediscovered");if(!found)return 1;script=*found;}
 else if(!assets.Track(path.string(),script,error)){Check(false,"track script: "+error);return 1;}
 ResourceManager resources(nullptr,&assets);ProjectSettings settings;settings.advancedFluidDynamics=true;
 Scene scene=Chain(script.id,"wave");EntityId ids[]={Id(scene,"West"),Id(scene,"Centre"),Id(scene,"East")};const auto body=Id(scene,"Float");
 RuntimeWorld driven;driven.ConfigureProject(settings);GameSnapshot snapshot;bool built=false;
 if(read){std::ifstream in(root/"chain.snapshot",std::ios::binary);std::string bytes{std::istreambuf_iterator<char>(in),{}};Scene saved;
  built=DecodeGameSnapshot(bytes,snapshot,error)&&WorldPersistence::SceneFrom(snapshot.participants,saved,error)&&driven.Build(saved,&resources,error,nullptr,nullptr,true)&&WorldPersistence::Prepare(driven,error)&&WorldPersistence::Restore(driven,snapshot.participants,error);
 }else built=driven.Build(scene,&resources,error);
 Check(built,"build or cold restore: "+error);if(!built)return 1;
 InputSystem input;auto tick=[&](RuntimeWorld&w){input.BeginFixedStep();StepAuthoritativeWorld(w,input,1.f/60);};
 auto grid=[&](RuntimeWorld&w,int i){return w.GridWater()->Find(ids[i]);};
 auto pos=[&](RuntimeWorld&w){return w.Physics().GetTransform(w.RuntimeBody(body)).position;};
 auto height=[&](RuntimeWorld&w,int domain,int col){float h=0;return grid(w,domain)->Surface(col,4,h)?h:-1.f;};
 auto state=[&](RuntimeWorld&w){auto s=w.Scripts()->Capture();return s.empty()?Json::object():Json::parse(s.front().json);};
 auto air=[&](RuntimeWorld&w){double a=0;for(int i=0;i<3;i++){auto*g=grid(w,i);a+=g->ExteriorAirMass();for(const auto&c:g->Cells())a+=c.airMass;}return a;};
 auto sample=[&](RuntimeWorld&w){auto pose=w.Physics().GetTransform(w.RuntimeBody(body));auto p=pose.position;
  auto v=w.Physics().GetLinearVelocity(w.RuntimeBody(body)),omega=w.Physics().GetAngularVelocity(w.RuntimeBody(body));
  Json j={{"x",p.x},{"y",p.y},{"z",p.z},{"qw",pose.rotation.w},{"qx",pose.rotation.x},{"qy",pose.rotation.y},{"qz",pose.rotation.z},
          {"vx",v.x},{"vy",v.y},{"vz",v.z},{"wx",omega.x},{"wy",omega.y},{"wz",omega.z},{"air",air(w)},{"script",state(w)}};
  for(int i=0;i<3;i++){auto*g=grid(w,i);j["q"+std::to_string(i)]=g->Quantity();j["net"+std::to_string(i)]=g->NetTransfer();j["initial"+std::to_string(i)]=g->InitialQuantity();j["added"+std::to_string(i)]=g->AddedQuantity();j["removed"+std::to_string(i)]=g->RemovedQuantity();}
  for(int col:{1,5,8})j["h"+std::to_string(col)]=height(w,2,col);
  return j;};
 auto same=[&](RuntimeWorld&w,const Json&expected){auto actual=sample(w);for(auto it=expected.begin();it!=expected.end();++it){if(it.key()=="script"){if(actual[it.key()]!=it.value())return false;}else if(std::abs(actual[it.key()].get<double>()-it.value().get<double>())>1e-5)return false;}return true;};
 auto healthy=[&](RuntimeWorld&w){if(w.Scripts())for(const auto&d:w.Scripts()->Diagnostics())std::cerr<<d.message<<'\n';return w.GridWater()&&w.GridWater()->Error().empty()&&w.Scripts()&&w.Scripts()->Diagnostics().empty();};
 if(read){const double restoredAir=air(driven);bool coldBounded=true,coldBalanced=true,coldAir=true;
  auto coldCheck=[&](){double net=0;for(int i=0;i<3;i++){auto*g=grid(driven,i);net+=g->NetTransfer();
    coldBalanced&=std::abs(g->Quantity()-(g->InitialQuantity()+g->NetTransfer()+g->AddedQuantity()-g->RemovedQuantity()))<1e-6&&g->AddedQuantity()==0&&g->RemovedQuantity()==0;
    for(const auto&cell:g->Cells())coldBounded&=cell.water>=-1e-10&&cell.water<=cell.capacity+1e-10&&cell.displaced>=0&&cell.airMass>=0;}
   coldBalanced&=std::abs(net)<1e-6;coldAir&=std::abs(air(driven)-restoredAir)<1e-6*std::max(1.,std::abs(restoredAir));};
  tick(driven);coldCheck();const auto first=state(driven);Check(first.value("steps",0)==25&&std::abs(first.value("lastPhase",0.)-.4)<1e-5,"first resumed step uses nonzero saved phase");
  for(int i=25;i<240;i++){tick(driven);coldCheck();if(i==119)Check(same(driven,Json::parse(snapshot.metadata)["mid"]),"cold receiver, ledgers and body match step 120");}
  Check(coldBounded&&coldBalanced&&coldAir,"cold continuation retains bounded network water and finite air every step");
  Check(same(driven,Json::parse(snapshot.metadata)["end"])&&healthy(driven),"cold continuation matches step 240");
 }else{
  auto quietScene=Chain(script.id,"quiet"),pulseScene=Chain(script.id,"pulse");RuntimeWorld quiet,pulse;quiet.ConfigureProject(settings);pulse.ConfigureProject(settings);
  if(!quiet.Build(quietScene,&resources,error)||!pulse.Build(pulseScene,&resources,error)){Check(false,"build matching controls: "+error);return 1;}
  double initial[3][3]={},initialAir[3]={};RuntimeWorld* worlds[]={&driven,&quiet,&pulse};
  for(int k=0;k<3;k++){for(int i=0;i<3;i++)initial[k][i]=grid(*worlds[k],i)->Quantity();initialAir[k]=air(*worlds[k]);}
  bool bounded=true,balanced=true,airBalanced=true;const int cols[]={1,5,8};int first[3]={-1,-1,-1},pulseFirst[3]={-1,-1,-1};float peak[3]={},pulsePeak[3]={},bodyDiff=0,pulseBodyDiff=0,maxImmersion=0,maxNet=0,recvWave=0,recvPulse=0;Json mid;
  for(int t=0;t<240;t++){
   tick(driven);tick(quiet);tick(pulse);
   auto p=pos(driven),q=pos(quiet),r=pos(pulse);bodyDiff=std::max(bodyDiff,glm::length(p-q));pulseBodyDiff=std::max(pulseBodyDiff,glm::length(r-q));
   recvWave=std::max(recvWave,float(std::abs(grid(driven,2)->NetTransfer()-grid(quiet,2)->NetTransfer())));
   recvPulse=std::max(recvPulse,float(std::abs(grid(pulse,2)->NetTransfer()-grid(quiet,2)->NetTransfer())));
   glm::vec3 c;maxImmersion=std::max(maxImmersion,grid(driven,2)->ImmersedBox(JudasWater::ReadBox(driven.Physics(),driven.RuntimeBody(body),glm::vec3(.2f)),c));
   for(int j=0;j<3;j++){
    const float x=2+(cols[j]+.5f)*.4f;auto clear=[&](glm::vec3 v){return glm::length(glm::vec2(v.x-x,v.z-.6f))>.38f;};
    if(clear(p)&&clear(q)&&clear(r)){
     float a=height(driven,2,cols[j]),b=height(quiet,2,cols[j]),c=height(pulse,2,cols[j]);
     if(a>=0&&b>=0&&c>=0){float dw=std::abs(a-b),dp=std::abs(c-b);peak[j]=std::max(peak[j],dw);pulsePeak[j]=std::max(pulsePeak[j],dp);if(first[j]<0&&dw>.0001f)first[j]=t;if(pulseFirst[j]<0&&dp>.0001f)pulseFirst[j]=t;}
    }
   }
   for(int k=0;k<3;k++){double totalNet=0;for(int i=0;i<3;i++){auto*g=grid(*worlds[k],i);totalNet+=g->NetTransfer();maxNet=std::max(maxNet,float(std::abs(g->NetTransfer())));
     balanced&=std::abs(g->Quantity()-(initial[k][i]+g->NetTransfer()+g->AddedQuantity()-g->RemovedQuantity()))<1e-6;
     balanced&=g->AddedQuantity()==0&&g->RemovedQuantity()==0;
     for(const auto&cell:g->Cells())bounded&=cell.water>=-1e-10&&cell.water<=cell.capacity+1e-10&&cell.displaced>=0&&cell.airMass>=0;
    }balanced&=std::abs(totalNet)<1e-6;airBalanced&=std::abs(air(*worlds[k])-initialAir[k])<1e-6*std::max(1.,std::abs(initialAir[k]));}
   if(t==23&&write){snapshot.project="chain-wave";snapshot.scene="chain";snapshot.content=std::string(64,'a');Check(WorldPersistence::Capture(driven,snapshot.participants,error),"capture wave network: "+error);}
   if(t==119&&write)mid=sample(driven);
   if(t==239&&write){snapshot.metadata=Json{{"mid",mid},{"end",sample(driven)}}.dump();std::ofstream out(root/"chain.snapshot",std::ios::binary);out<<EncodeGameSnapshot(snapshot);Check(bool(out),"write cold snapshot");}
  }
  std::cout<<"chain wave bodyDiff="<<bodyDiff<<" pulseBodyDiff="<<pulseBodyDiff<<" immersion="<<maxImmersion<<" maxTransfer="<<maxNet<<" receiverWaveNetDiff="<<recvWave<<" receiverPulseNetDiff="<<recvPulse<<" accepted="<<state(driven).value("accepted",0)<<" pulseAccepted="<<state(pulse).value("accepted",0)<<'\n';
  for(int j=0;j<3;j++)std::cout<<"receiver col="<<cols[j]<<" waveFirst="<<first[j]<<" wavePeak="<<peak[j]<<" pulseFirst="<<pulseFirst[j]<<" pulsePeak="<<pulsePeak[j]<<'\n';
  Check(healthy(driven)&&healthy(quiet)&&healthy(pulse),"all authoritative worlds healthy");
  Check(bounded&&balanced&&airBalanced,"closed network preserves per-grid reciprocal water and total finite air every step");
  Check(state(driven).value("accepted",0)==120&&state(pulse).value("accepted",0)==1,"wave and impulse accepted by physical grid");
  Check(maxNet>.001&&recvWave>.001&&recvPulse>.001&&maxImmersion>.01&&bodyDiff>.001&&pulseBodyDiff>.001,"reciprocal exchange and immersed floating body respond in both cases");
  Check(first[0]>=0&&first[1]>first[0]&&first[2]>first[0],"periodic drive reaches near receiver before both farther probes");
  Check(pulseFirst[0]>=0&&pulseFirst[1]>pulseFirst[0]&&pulseFirst[2]>pulseFirst[1],"impulse causes ordered receiver surface response");
  pulse.Destroy();quiet.Destroy();
 }
 driven.Destroy();resources.Shutdown();if(argc==1)fs::remove_all(root);
 std::cout<<"chain wave failures="<<failures<<'\n';return failures?1:0;
}
