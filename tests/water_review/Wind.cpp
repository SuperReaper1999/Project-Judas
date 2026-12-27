#include "WaterReview.h"
#include "SceneFingerprint.h"
#include "SaveArchive.h"
#include <array>

namespace WaterReview {
namespace {
void Basins(Scene &scene) {
    scene.Settings().name="Windbreaks";
    scene.Settings().sunDirection={.22f,.85f,.28f};
    scene.Settings().ambientColor={.36f,.42f,.49f};
    auto &owner=scene.CreateObject("Wind / A or D to change");
    auto &field=owner.weather.emplace();
    field.seed=423;
    field.profile.wind={0,0,0};
    field.profile.gust=0;
    owner.ui=SceneUIComponent{"c0ac0000000000000000000000000005","review"};
    owner.scripts.push_back({1,"c0ac0000000000000000000000000007",true,"{}"});
    auto &gravity=scene.CreateObject("Gravity").gravity.emplace();
    gravity.kind=SceneGravityKind::Uniform;
    gravity.regionRadius=10000;
    for(float sign:{-1.f,1.f}){
        auto &basin=scene.CreateObject(sign<0?"North pool / open at left":"South pool / open at right");
        basin.transform.position={0,0,sign*1.85f};
        auto &g=basin.fluidVolume.emplace();
        g.spacing=.25f;g.countX=40;g.countY=7;g.countZ=12;g.fillHeight=1.12f;
        g.color={.03f,.34f,.45f};
    }
    auto box=[&](const char *label,glm::vec3 position,glm::vec3 half,glm::vec3 color,bool solid=true)->SceneObject&{
        auto &o=scene.CreateObject(label);
        o.transform.position=position;
        auto &r=o.render.emplace();
        r.color=color;r.halfExtents=half;
        if(solid)o.body.emplace().halfExtents=half;
        return o;
    };
    for(float sign:{-1.f,1.f}){
        auto &b=box("Float / no wind component",{0,1.25f,sign*1.85f},{.19f,.14f,.19f},
                    sign<0?glm::vec3(1,.28f,.03f):glm::vec3(.95f,.8f,.06f));
        b.body->motion=SceneBodyMotion::Dynamic;
        b.body->mass=13.f;
        b.body->restitution=0;
    }
    const glm::vec3 rim{.36f,.41f,.45f};
    box("Pool floor",{0,-.15f,0},{5.34f,.15f,3.69f},{.22f,.38f,.38f});
    box("Divider",{0,.64f,0},{5,.64f,.35f},rim);
    for(float sign:{-1.f,1.f}){
        box("Low rim",{0,.64f,sign*3.52f},{5,.64f,.17f},rim);
        box("End wall",{sign*5.17f,.64f,0},{.17f,.64f,3.69f},rim);
        box("Windbreak",{-sign*5.42f,1.5f,sign*1.85f},{.08f,1.5f,1.83f},{.065f,.16f,.22f});
        box("Coping",{-sign*5.42f,3.05f,sign*1.85f},{.11f,.05f,1.84f},{.9f,.68f,.21f},false);
    }
    for(int x=-4;x<=4;++x){
        box("1 metre spacing",{float(x),1.29f,0},{.03f,.01f,.32f},x?glm::vec3(.94f):glm::vec3(.09f),false);
        for(float sign:{-1.f,1.f})
            box("Distance mark",{float(x),.006f,sign*1.85f},{.026f,.005f,1.46f},{.77f,.85f,.88f},false);
    }
    box("Deck",{0,-.5f,0},{30,.2f,30},{.12f,.16f,.19f},false);
}

struct Sample {
    double speed=0,energy=0,level=0,drift=0,wind=0;
};
using Pair=std::array<Sample,2>;
Sample Read(const JudasWater::Grid &grid){
    Sample s;
    const auto &n=grid.Configuration().cells;
    const double unit=std::pow(grid.Configuration().cellSize,3.);
    for(int z=0;z<n.z;++z)
        for(int x=0;x<n.x;++x){
            double height=0;
            for(int y=0;y<n.y;++y)height+=grid.Cells()[grid.Index(x,y,z)].water;
            if(x<3 || x>=n.x-3)
                s.level+=(x<3?-1:1)*height/(3*n.z*unit)*grid.Configuration().cellSize;
        }
    s.energy=grid.Stats().kineticEnergy;
    s.speed=grid.Stats().rmsSpeed;
    return s;
}

Pair Run(Lab& lab,Scene scene,const char *name,int direction,bool gust,bool buoys=false){
    if(!buoys)
        for(auto id:{5,6})scene.Find(id)->body.reset();
    InputSystem input;
    std::string error;
    Check(input.SetMap(lab.project.Settings().input,error),error);
    JobSystem jobs(2);
    ResourceManager resources(nullptr,&lab.assets,&jobs);
    RuntimeWorld world;
    world.ConfigureProject(lab.project.Settings());
    Check(world.Build(scene,&resources,error),error);
    auto a=world.GridWater()->Find(3),b=world.GridWater()->Find(4);
    Check(a && b,"wind grid missing");
    Pair peak{},r{};
    double calm=0;
    Pair growing{};
    double low=1000,high=-1000;
    for(int i=0;i<640;++i){
        input.BeginFrame();
        input.SetPhysical("key:D",i==36 && direction==1);
        input.SetPhysical("key:A",i==36 && direction==-1);
        input.SetPhysical("key:G",i==35 && !gust);
        input.SetPhysical("key:Space",i==335);
        input.BeginFixedStep();
        StepAuthoritativeWorld(world,input,1.f/60);
        Check(world.GridWater()->Error().empty(),"wind region paused "+world.GridWater()->Error());
        Check(world.Scripts()->Diagnostics().empty(),"wind script error");
        const double air=world.SampleWeather({0,1.2,0}).wind.x;
        if(i>155 && i<333){
            low=std::min(low,air);
            high=std::max(high,air);
        }
        for(int k=0;k<2;++k){
            auto &grid=k?*b:*a;
            Check(std::abs(grid.Quantity()-grid.InitialQuantity())<1e-6 && grid.AddedQuantity()==0 &&
                  grid.RemovedQuantity()==0,"wind changed the water ledger");
            auto &q=r[k];
            q=Read(grid);
            q.wind=air;
            if(buoys)q.drift=world.Physics().GetTransform(world.RuntimeBody(5+k)).position.x;
            if(i>=150 && i<335){
                if(q.speed>peak[k].speed)peak[k].speed=q.speed;
                if(q.energy>peak[k].energy)peak[k].energy=q.energy;
                if(std::abs(q.level)>std::abs(peak[k].level))peak[k].level=q.level;
                if(std::abs(q.drift)>std::abs(peak[k].drift))peak[k].drift=q.drift;
            }
            if(i<40)calm=std::max(calm,q.energy);
        }
        if(i==90)growing=r;
        if(i%100==0)std::cout<<name<<" "<<i<<" air="<<air<<" u="<<r[0].speed<<","<<r[1].speed
                             <<" level="<<r[0].level<<","<<r[1].level<<" x="<<r[0].drift<<","<<r[1].drift<<std::endl;
    }
    world.Destroy();
    resources.Shutdown();
    std::cout<<name<<" peak="<<peak[0].energy<<","<<peak[1].energy<<" level="<<peak[0].level<<","<<peak[1].level
        <<" speed="<<peak[0].speed<<","<<peak[1].speed<<" x="<<peak[0].drift<<","<<peak[1].drift
        <<" calm="<<calm<<" end="<<r[0].energy<<","<<r[1].energy<<" wind="<<low<<".."<<high<<std::endl;
    Check(gust && direction?high-low>1:high-low<.01,"gust state");
    if(direction && scene.Find(3)->fluidVolume->windResponse>0 && !buoys){
        const int exposed=direction>0?0:1;
        const auto &p=peak[exposed];
        Check(growing[exposed].energy<p.energy*.5 && p.energy>calm*5,"wind did not develop over time");
        Check(r[exposed].energy<p.energy*.4 && r[exposed].wind==0,"wind failed to decay after calm");
        Check(direction*p.level>.015 && std::abs(peak[1-exposed].level)<.0001,"wrong direction or exposed lee");
    }
    return peak;
}
}

void Lab::Wind(bool qualify){
    EditorDocument doc;
    auto &scene=doc.GetScene();
    Basins(scene);
    Check(doc.SaveAs((root/"Scenes/Wind.judas").string(),error),error);
    const auto plain=scene;
    doc.BeginEdit();
    for(auto id:{3,4})scene.Find(id)->fluidVolume->windResponse=1;
    doc.CommitEdit();
    Check(doc.IsDirty(),"wind edit failed");
    doc.Undo();
    Check(!doc.IsDirty() && ScenesEqual(plain,scene),"wind undo");
    doc.Redo();
    Check(doc.IsDirty(),"wind redo");
    Check(doc.Save(error),error);
    EditorDocument reopened;
    Check(reopened.Load(doc.Path(),error),error);
    Check(ScenesEqual(reopened.GetScene(),scene),"wind reopen");
    if(!qualify)return;
    const auto active=reopened.GetScene();
    std::string text,off,hash,offHash;
    Check(SaveSceneToString(plain,off) && off.find("fluid-volume.wind-response")==std::string::npos,"changed dry default");
    Check(ComputeSceneFingerprint(plain,offHash,error) && ComputeSceneFingerprint(active,hash,error)
          && hash!=offHash,"missing wind compatibility tag");
    Check(SaveSceneToString(active,text),"serialize wind response");
    auto pos=text.find("fluid-volume.wind-response ");
    Check(pos!=std::string::npos,"missing authored wind field");
    text.insert(pos+std::string("fluid-volume.wind-response ").size(),"9");
    auto rejected=plain;
    Check(!LoadSceneFromString(text,rejected,error) && ScenesEqual(plain,rejected),"invalid wind response accepted");
    // The stress sampler is bounded independent of grid size and ignores dry
    // columns and full tanks.
    JudasWater::Grid grid;
    JudasWater::Settings settings;
    settings.cells={17,5,11};
    Check(grid.Initialize(settings,error),error);
    int calls=0;
    auto count=[&](glm::vec3,glm::vec3){++calls;return glm::vec3(1,0,0);};
    grid.ApplyWind(1.f/60,count);
    Check(!calls,"dry grid queried weather");
    Check(grid.Initialize(settings,error),error);
    grid.Fill([](glm::vec3 p){return p.y<.8f;});
    Check(grid.Step(1.f/60,error),error);
    grid.ApplyWind(1.f/60,count);
    Check(calls==16,"surface patch sampling budget");
    Check(grid.Initialize(settings,error),error);
    grid.Fill([](glm::vec3){return true;});
    calls=0;grid.ApplyWind(1.f/60,count);
    Check(!calls,"full grid received air forcing");
    auto right=Run(*this,active,"right",1,true);
    auto left=Run(*this,active,"left",-1,true);
    auto steady=Run(*this,active,"steady",1,false);
    auto disabled=Run(*this,plain,"disabled",1,true);
    auto still=Run(*this,active,"still",0,true);
    auto buoys=Run(*this,active,"buoys",1,true,true);
    Check(std::abs(right[0].energy-steady[0].energy)>10,"gusts ignored");
    for(int i=0;i<2;++i){
        Check(still[i].level==disabled[i].level && still[i].speed==disabled[i].speed &&
              still[i].energy==disabled[i].energy,"wind applied without opt-in");
        Check(std::abs((i?right:left)[i].level-still[i].level)<1e-6,"windbreak leak");
    }
    Check(buoys[0].drift>.07 && std::abs(buoys[1].drift)<.03,"expected differential float drift");
}
} // namespace WaterReview
