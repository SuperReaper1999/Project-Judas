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

namespace {
using Json=nlohmann::json;
int failures=0;
void Check(bool value,const std::string &label){if(!value){++failures;std::cerr<<"FAIL shore: "<<label<<'\n';}}
Scene ShoreScene(const AssetId &script,bool driven,bool flat){
    Scene scene;
    auto &gravity=scene.CreateObject("Gravity");gravity.gravity=SceneGravityComponent{};
    gravity.gravity->kind=SceneGravityKind::Uniform;gravity.gravity->regionRadius=10000;
    auto &beach=scene.CreateObject("Beach solid");beach.body=SceneBodyComponent{};
    beach.body->halfExtents={5,2,1.4f};
    const float angle=flat?0.f:std::atan(.15f);
    beach.transform.rotation=glm::angleAxis(angle,glm::vec3(0,0,1));
    beach.transform.position={0,flat?-2.f:.6f-2.f/std::cos(angle),0};
    auto &body=scene.CreateObject("Float");body.body=SceneBodyComponent{};
    body.body->motion=SceneBodyMotion::Dynamic;body.body->halfExtents=glm::vec3(.2f);body.body->mass=32;
    body.transform.position={-.5f,.9f,0};
    auto &water=scene.CreateObject("Coast");water.fluidVolume=SceneFluidVolumeComponent{};
    auto &f=*water.fluidVolume;f.spacing=.4f;f.countX=20;f.countY=8;f.countZ=6;
    f.fillHeight=.8f;f.seaEdge=2;f.fillOutline={{0,0},{8,0},{8,2.4f},{0,2.4f}};
    water.scripts.push_back({1,script,true,driven?"{\"drive\":true}":"{\"drive\":false}"});
    return scene;
}
EntityId Id(const Scene &scene,const char *name){for(const auto&o:scene.Objects())if(o.name==name)return o.id;return 0;}
}
int main(int argc,char **argv){
    namespace fs=std::filesystem;
    const std::string mode=argc==3?argv[1]:"local";
    const bool cold=mode=="--shore-write"||mode=="--shore-read", read=mode=="--shore-read";
    if(argc!=1 && !(argc==3 && cold)) {
        std::cerr<<"usage: judas_game_water_shore_tests [--shore-write DIR | --shore-read DIR]\n";
        return 2;
    }
    const auto root=cold?fs::absolute(argv[2]):fs::temp_directory_path()/("judas-shore-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root/"Assets");const auto scriptPath=root/"Assets/shore.js";
    if(!read){std::ofstream file(scriptPath);file<<R"JS(import {world} from 'judas';
export const properties={drive:{type:'boolean',default:true}};
export default class {
 constructor({entity,properties}){this.entity=entity;this.drive=properties.drive;this.state={steps:0,phase:0};}
 fixedUpdate(dt){const water=this.entity.gridWater;
  if(this.state.steps===0&&!water.setSeaLevel(1.1))throw Error('high sea');
  if(this.state.steps===180&&!water.setSeaLevel(.55))throw Error('low sea');
  this.state.lastPhase=this.state.phase;
  if(this.drive&&this.state.steps<60)water.driveWave({x:-3.2,y:.5,z:0},{x:5000,y:0,z:0},1,this.state.phase,dt,.65);
  this.state.phase=(this.state.phase+dt)%1;this.state.steps++;
 }
})JS";}
    AssetDatabase assets;assets.Scan(root.string(),(root/"Assets").string());AssetRecord script;std::string error;
    if(read){const auto*found=assets.FindByRelativePath("Assets/shore.js");Check(found!=nullptr,"cold process rediscovers script");if(!found)return 1;script=*found;}
    else if(!assets.Track(scriptPath.string(),script,error)){Check(false,"track script: "+error);return 1;}
    ResourceManager resources(nullptr,&assets);ProjectSettings settings;settings.advancedFluidDynamics=true;
    Scene scene=ShoreScene(script.id,true,false);const auto waterId=Id(scene,"Coast"),bodyId=Id(scene,"Float"),beachId=Id(scene,"Beach solid");
    RuntimeWorld driven;driven.ConfigureProject(settings);GameSnapshot snapshot;bool okay=false;
    if(read){std::ifstream file(root/"shore.snapshot",std::ios::binary);std::string bytes{std::istreambuf_iterator<char>(file),{}};Scene saved;
        okay=DecodeGameSnapshot(bytes,snapshot,error)&&WorldPersistence::SceneFrom(snapshot.participants,saved,error)&&
             driven.Build(saved,&resources,error,nullptr,nullptr,true)&&WorldPersistence::Prepare(driven,error)&&WorldPersistence::Restore(driven,snapshot.participants,error);
    } else okay=driven.Build(scene,&resources,error);
    Check(okay,"build or cold restore: "+error);if(!okay)return 1;
    InputSystem input;
    auto tick=[&](RuntimeWorld&w){input.BeginFixedStep();StepAuthoritativeWorld(w,input,1.f/60);};
    auto grid=[&](RuntimeWorld&w){return w.GridWater()->Find(waterId);};
    auto height=[&](RuntimeWorld&w,int x){float h=0;return grid(w)->Surface(x,4,h)?h:-1.f;};
    auto position=[&](RuntimeWorld&w){return w.Physics().GetTransform(w.RuntimeBody(bodyId)).position;};
    auto state=[&](RuntimeWorld&w){auto entries=w.Scripts()->Capture();return entries.empty()?Json::object():Json::parse(entries.front().json);};
    auto wetMask=[&](RuntimeWorld&w){unsigned mask=0;for(int i=0;i<12;++i){const float x=3.f+.4f*i;
        if(grid(w)->WetPoint({x-4,.15f*x+.06f,.6f}))mask|=1u<<i;}return mask;};
    auto wetCount=[&](unsigned mask){int count=0;while(mask){count+=mask&1u;mask>>=1;}return count;};
    // The circumscribed sphere excludes the moving box at every orientation.
    auto clearWet=[&](glm::vec3 p){unsigned mask=0;for(int i=0;i<12;++i){const float x=3.f+.4f*i;
        if(glm::length(glm::vec3(x-4,.15f*x+.06f,.6f)-p)>.347f)mask|=1u<<i;}return mask;};
    auto clearColumn=[&](glm::vec3 p,int x){const float lo=-4+x*.4f,hi=lo+.4f;
        const float dx=std::max({lo-p.x,0.f,p.x-hi}),dz=std::max({.4f-p.z,0.f,p.z-.8f});
        return dx*dx+dz*dz>.347f*.347f;};
    auto airLedger=[&](RuntimeWorld&w){
        const auto*g=grid(w);double mass=g->ExteriorAirMass();
        for(const auto &cell:g->Cells())mass+=cell.airMass;
        return mass;
    };
    auto sample=[&](RuntimeWorld&w){const auto p=position(w);const auto*g=grid(w);
        return Json{{"h7",height(w,7)},{"h11",height(w,11)},{"x",p.x},{"y",p.y},{"z",p.z},
                    {"quantity",g->Quantity()},{"added",g->AddedQuantity()},{"removed",g->RemovedQuantity()},
                    {"air",airLedger(w)},{"wet",wetMask(w)}};};
    auto matches=[&](RuntimeWorld&w,const Json&expected){const auto p=position(w);const auto*g=grid(w);
        return std::abs(height(w,7)-expected.at("h7").get<float>())<1e-4f&&std::abs(height(w,11)-expected.at("h11").get<float>())<1e-4f&&
               glm::length(p-glm::vec3(expected["x"].get<float>(),expected["y"].get<float>(),expected["z"].get<float>()))<1e-3f&&
               std::abs(g->Quantity()-expected["quantity"].get<double>())<1e-7&&std::abs(g->AddedQuantity()-expected["added"].get<double>())<1e-7&&
               std::abs(g->RemovedQuantity()-expected["removed"].get<double>())<1e-7&&
               std::abs(airLedger(w)-expected["air"].get<double>())<1e-6&&wetMask(w)==expected["wet"].get<unsigned>();};
    auto healthy=[&](RuntimeWorld&w){
        if(w.GridWater()&&!w.GridWater()->Error().empty())std::cerr<<w.GridWater()->Error()<<'\n';
        if(w.Scripts())for(const auto &d:w.Scripts()->Diagnostics())std::cerr<<d.message<<'\n';
        return w.GridWater()&&w.GridWater()->Error().empty()&&w.Scripts()&&w.Scripts()->Diagnostics().empty();
    };
    if(read){float level=0,max=0;bool controlled=false;Check(driven.GridWater()->SeaLevel(waterId,level,controlled,max)&&controlled&&std::abs(level-1.1f)<1e-6f,"cold target restored");
        tick(driven);auto first=state(driven);Check(first.value("steps",0)==31&&std::abs(first.value("lastPhase",0.)-.5)<1e-5,"first resumed callback restores wave phase");
        for(int i=0;i<44;++i)tick(driven);
        const auto expected=Json::parse(snapshot.metadata);const auto highState=state(driven);
        Check(healthy(driven)&&highState.value("steps",0)==75&&matches(driven,expected.at("high")),
              "cold high-water wave and body match uninterrupted continuation");
        for(int i=0;i<285;++i)tick(driven);
        Check(driven.GridWater()->SeaLevel(waterId,level,controlled,max)&&controlled&&std::abs(level-.55f)<1e-6f&&
              state(driven).value("steps",0)==360&&healthy(driven)&&matches(driven,expected.at("low")),
              "cold continuation crosses low-water target and preserves physical fields and signed receipts");
    } else {
        auto controlScene=ShoreScene(script.id,false,false),flatScene=ShoreScene(script.id,false,true);
        RuntimeWorld control,flat;control.ConfigureProject(settings);flat.ConfigureProject(settings);
        if(!control.Build(controlScene,&resources,error)||!flat.Build(flatScene,&resources,error)){Check(false,"build controls: "+error);return 1;}
        const double initial=grid(driven)->Quantity(),controlInitial=grid(control)->Quantity(),flatInitial=grid(flat)->Quantity();
        const double initialAir=airLedger(driven),controlAir=airLedger(control),flatAir=airLedger(flat);
        float peak[4]={};int at[4]={},first[4]={-1,-1,-1,-1},firstRise[4]={-1,-1,-1,-1};const int cols[4]={3,7,11,14};
        float bodyDifference=0,maxImmersion=0,minImmersion=1,maxSpeed=0,maxLateral=0;
        unsigned highMask=0,lowMask=0,flatMask=0,highClear=0,lowClear=0,flatClear=0;
        int contactsHigh=0,contactsLow=0,maxWaveWetDifference=0;
        double highAdded=0,highRemoved=0;bool bounded=true,balanced=true,airBalanced=true,contactQuery=true;Json highReference;
        const auto bodyHandle=driven.RuntimeBody(bodyId),beachHandle=driven.RuntimeBody(beachId);
        for(int i=0;i<360;++i){
            // Water bakes moving geometry before the physics integration in this step.
            const auto preDriven=position(driven),preControl=position(control),preFlat=position(flat);
            tick(driven);tick(control);tick(flat);const auto*g=grid(driven);
            for(int j=0;j<4;++j){const float a=height(driven,cols[j]),b=height(control,cols[j]);if(a>=0&&b>=0&&clearColumn(preDriven,cols[j])&&clearColumn(preControl,cols[j])){const float d=std::abs(a-b);if(d>peak[j]){peak[j]=d;at[j]=i;}if(first[j]<0&&d>.002f)first[j]=i;if(firstRise[j]<0&&a-b>.002f)firstRise[j]=i;}}
            bodyDifference=std::max(bodyDifference,glm::length(position(driven)-position(control)));
            maxLateral=std::max({maxLateral,std::abs(position(driven).z),std::abs(position(control).z),std::abs(position(flat).z)});
            glm::vec3 centre;const float immersion=g->ImmersedBox(JudasWater::ReadBox(driven.Physics(),bodyHandle,glm::vec3(.2f)),centre);
            if(i<180)maxImmersion=std::max(maxImmersion,immersion);else minImmersion=std::min(minImmersion,immersion);
            maxSpeed=std::max(maxSpeed,glm::length(driven.Physics().GetLinearVelocity(bodyHandle)));
            std::vector<PhysicsWorld::BodyContactSample> samples;const bool observed=driven.Physics().ReadBodyContactSample(bodyHandle,samples);contactQuery &= observed;
            for(const auto &c:samples)if(c.other.id==beachHandle.id&&c.other.world==beachHandle.world)
                (i<180?contactsHigh:contactsLow)++;
            if(i<180)maxWaveWetDifference=std::max(maxWaveWetDifference,wetCount((wetMask(driven)^wetMask(control))&clearWet(preDriven)&clearWet(preControl)));
            for(const auto &entry : {std::pair<RuntimeWorld*,double>{&driven,initial}, {&control,controlInitial}, {&flat,flatInitial}}){
                const auto *observedGrid=grid(*entry.first);
                balanced &= std::abs(observedGrid->Quantity()-(entry.second+observedGrid->AddedQuantity()-observedGrid->RemovedQuantity()))<1e-6;
                for(const auto &cell:observedGrid->Cells())
                    bounded &= cell.water>=-1e-10&&cell.water<=cell.capacity+1e-10&&cell.displaced>=0&&cell.airMass>=0;
            }
            for(const auto &entry : {std::pair<RuntimeWorld*,double>{&driven,initialAir}, {&control,controlAir}, {&flat,flatAir}})
                airBalanced &= std::abs(airLedger(*entry.first)-entry.second)<1e-6*std::max(1.,std::abs(entry.second));
            if(i==29&&mode=="--shore-write"){snapshot.project="shore-proof";snapshot.scene="shore";snapshot.content=std::string(64,'a');Check(WorldPersistence::Capture(driven,snapshot.participants,error)&&snapshot.participants.at("grid-water").version==2,"save active shore: "+error);}
            if(i==74&&mode=="--shore-write") highReference=sample(driven);
            if(i==179){highMask=wetMask(driven);flatMask=wetMask(flat);highClear=clearWet(preDriven);flatClear=clearWet(preFlat);highAdded=g->AddedQuantity();highRemoved=g->RemovedQuantity();}
            if(i==359&&mode=="--shore-write"){
                snapshot.metadata=Json{{"high",highReference},{"low",sample(driven)}}.dump();
                std::ofstream out(root/"shore.snapshot",std::ios::binary);out<<EncodeGameSnapshot(snapshot);Check(bool(out),"write cold snapshot");
            }
            if(i==359){lowMask=wetMask(driven);lowClear=clearWet(preDriven);}
        }
        const auto*g=grid(driven);const unsigned commonClear=highClear&lowClear&flatClear;
        std::cout<<"shore highWet="<<wetCount(highMask&commonClear)<<" lowWet="<<wetCount(lowMask&commonClear)<<" flatHighWet="<<wetCount(flatMask&commonClear)
                 <<" receded="<<wetCount(highMask&~lowMask&commonClear)<<" waveChangedWet="<<maxWaveWetDifference<<" addedHigh="<<highAdded<<" removedHigh="<<highRemoved<<" addedFinal="<<g->AddedQuantity()<<" removedFinal="<<g->RemovedQuantity()<<" initial="<<initial<<" quantity="<<g->Quantity()<<" bodyDiff="<<bodyDifference<<" immersionHighMax="<<maxImmersion<<" immersionLowMin="<<minImmersion<<" contactsHigh="<<contactsHigh<<" contactsLow="<<contactsLow<<" maxSpeed="<<maxSpeed<<" maxAbsZ="<<maxLateral<<'\n';
        for(int j=0;j<4;++j)std::cout<<"shore wave col="<<cols[j]<<" maxDiff="<<peak[j]<<" peakIndex="<<at[j]<<" firstIndex="<<first[j]<<" firstRiseIndex="<<firstRise[j]<<'\n';
        Check(healthy(driven)&&healthy(control)&&healthy(flat),"all three authoritative worlds advance without faults");
        Check(bounded&&balanced&&airBalanced,"all three grids remain bounded and reconcile water receipts and air ledger at every step");
        Check(highAdded>.01&&g->RemovedQuantity()>highRemoved+.01,"high and low sea targets exchange real water in both directions");
        Check(contactQuery&&contactsHigh>0&&contactsLow>0&&maxImmersion>.01f&&minImmersion<maxImmersion-.005f&&bodyDifference>.01f,
              "float contacts the slope, changes immersion across sea levels and responds to the wave");
        Check(wetCount(highMask&commonClear)>wetCount(lowMask&commonClear)&&wetCount(highMask&~lowMask&commonClear)>0&&
              wetCount(flatMask&commonClear)>wetCount(highMask&commonClear),
              "physical wet points recede on the slope and differ from the flat control");
        Check(maxWaveWetDifference>0,"wave changes at least one physical shore wet witness versus undriven slope");
        Check(firstRise[0]>=0&&firstRise[1]>firstRise[0]&&firstRise[2]>firstRise[1]&&firstRise[2]<180,
              "a positive physical height difference arrives later at deeper-to-shallower columns");
        control.Destroy();flat.Destroy();
    }
    driven.Destroy();resources.Shutdown();if(!cold)fs::remove_all(root);
    std::cout<<"shore integration failures="<<failures<<'\n';return failures?1:0;
}
