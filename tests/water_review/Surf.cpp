#include "WaterReview.h"
#include <algorithm>

namespace WaterReview {
namespace {
struct Result{
    int atDeep=-1,atShelf=-1,reached=-1,finalFront=-1,front=-1,overhangs=0;
    float crest=0,runup=0,surge=0,steepness=0,lift=0,fall=0,shoalVelocity=0;
    double fastest=0;
};

enum class Trial { Calm, Pulse, Flat, Train, PulseAndTrain };
Result Study(Lab &lab,Scene scene,EntityId owner,Trial trial){
    const bool level=trial==Trial::Flat, repeat=trial==Trial::Train;
    const bool wave=trial!=Trial::Calm, follow=trial==Trial::PulseAndTrain;
    std::string error;
    // The comparison tank has the same offshore depth, grid, wave drive
    // and sea setting all the way to the end wall.
    if(level){
        scene.Find(1)->landscape.reset();
        scene.Find(1)->body.reset();
        scene.Find(owner)->fluidVolume->fillOutline.clear();
    }
    JobSystem jobs(2);
    ResourceManager resources(nullptr,&lab.assets,&jobs);
    RuntimeWorld world;
    world.ConfigureProject(lab.project.Settings());
    Check(world.Build(scene,&resources,error),error);
    InputSystem input;
    Check(input.SetMap(lab.project.Settings().input,error),error);
    auto *g=world.GridWater()->Find(owner);
    Check(g,"missing surf");
    const auto& cfg=g->Configuration();
    auto n=cfg.cells;
    const float h=cfg.cellSize;
    Check(cfg.origin==glm::vec3(-6,0,-2) && h==.25f && n==glm::ivec3(44,9,16),"surf lattice");
    std::cout<<"Surf "<<(level?"level":repeat?"train":follow?"replay":wave?"single":"quiet")
             <<" initial "<<g->InitialQuantity()<<'\n';
    Result r;
    double air=0;
    int voids=0;
    for(int i=0;i<(follow?1850:610);++i){
        input.BeginFrame();
        input.SetPhysical("key:Space",wave && i==90 && !repeat);
        input.SetPhysical("key:F",(repeat && (i==90 || i==456)) || (follow && (i==503 || i==1530)));
        input.BeginFixedStep();
        StepAuthoritativeWorld(world,input,1.f/60);
        Check(world.GridWater()->Error().empty(),"surf paused "+std::to_string(i)+" "+world.GridWater()->Error());
        Check(world.Scripts()->Diagnostics().empty(),"surf script error");
        Check(std::abs(g->Quantity()-g->InitialQuantity()-g->AddedQuantity()+g->RemovedQuantity())<1e-6,"unaccounted surf transfer");
        if(!i)air=g->Stats().totalAirMass;
        Check(std::abs(g->Stats().totalAirMass-air)<1e-6,"unaccounted surf air");
        for(auto &p:g->Air()){
            if(p.unresolved && p.mass>0 && p.volume>.0625)++voids;
            Check(p.pressure>-101325 && std::isfinite(p.pressure),"invalid air pressure");
        }
        const auto body=world.Physics().GetTransform(world.RuntimeBody(3)).position;
        r.fastest=std::max(r.fastest,g->Stats().maximumSpeed);
        if(i<90)continue;
        r.lift=std::max(r.lift,body.y-1.5f);
        r.fall=std::max(r.fall,1.5f-body.y);
        // Independent physical transect, away from the float and the drive.
        int front=-1;
        float last=0;
        for(int x=8;x<n.x;++x){
            float top=0;
            if(!g->Surface(x,4,top))continue;
            double depth=0;
            bool wet=false,gap=false;
            for(int y=0;y<n.y;++y){
                int k=g->Index(x,y,4);
                depth+=g->Cells()[k].water;
                float unused;
                if(g->CellSurface(k,unused)){
                    if(gap)++r.overhangs;
                    wet=true;
                }else if(wet)gap=true;
            }
            depth/=h*h;
            if(depth<.025)continue;
            front=x;
            if(x==10 && top>1.525f && r.atDeep<0)r.atDeep=i-90;
            if(x==29){
                if(top>1.525f && r.atShelf<0)r.atShelf=i-90;
                if(i<275)r.crest=std::max(r.crest,top-1.5f);
            }
            if(x>=36){
                if(r.reached<0)r.reached=i-90;
                r.runup=std::max(r.runup,top-1.5f);
            }
            if(x>=29 && i<300){
                auto v=g->Velocity(g->ToWorld({(x+.5f)*h,top-.03f,4.5f*h}));
                r.shoalVelocity=std::max(r.shoalVelocity,v.x);
                r.surge=std::max(r.surge,v.x/float(std::sqrt(9.81*depth)));
                r.steepness=std::max(r.steepness,(last-top)/h);
            }
            last=top;
        }
        r.finalFront=front;
        r.front=std::max(r.front,front);
    }
    std::cout<<"Surf outcome: deep="<<r.atDeep<<" shallow="<<r.atShelf<<" crest="<<r.crest
             <<" speed="<<r.shoalVelocity<<" ratio="<<r.surge<<" slope="<<r.steepness
             <<" front="<<r.front<<" firstWet="<<r.reached<<" finalFront="<<r.finalFront<<" rise="<<r.runup
             <<" lift="<<r.lift<<" fall="<<r.fall<<" gaps="<<r.overhangs
             <<" air="<<air<<" unresolved="<<voids<<" peak="<<r.fastest<<" final="<<g->Quantity()<<" in="<<g->AddedQuantity()
             <<" out="<<g->RemovedQuantity()<<'\n';
    world.Destroy();
    resources.Shutdown();
    return r;
}
}

void Lab::Surf(bool qualify){
    EditorDocument doc;
    EditorContext c{doc,project,panels,requests,host,assets};
    auto dry=TerrainV2::Create(49,17,.25f,8);
    dry.bottom=-2;dry.top=6;
    dry.layerColours={{{.82f,.61f,.36f},{.48f,.36f,.24f},{.12f,.26f,.25f},{.28f,.29f,.25f}}};
    for(unsigned i=0;i<dry.heights.size();++i){
        float x=.25f*(i%49)-6,z=.25f*(i/49)-2;
        float ripple=.3f+.15f*std::sin(4.f*z+.8f*x)+.12f*std::cos(7.f*x-1.3f*z);
        dry.heights[i]=1.5f+std::max(0.f,x-3)*.25f;
        float reef=glm::smoothstep(1.f,6.f,-x);
        dry.weights[i]={(1-ripple)*(1-reef),ripple*(1-reef),reef,0};
    }
    Base(c,dry,"Surf");
    auto &scene=doc.GetScene();
    auto &marker=scene.CreateObject("Buoy");
    marker.transform.position={.75f,1.62f,.75f};
    marker.ui=SceneUIComponent{"c0ac0000000000000000000000000005","review"};
    marker.scripts.push_back({1,"c0ac0000000000000000000000000008",true,"{}"});
    marker.render.emplace();
    marker.render->color={1,.23f,.025f};
    marker.body.emplace();
    marker.body->motion=SceneBodyMotion::Dynamic;
    marker.body->restitution=0;
    marker.render->halfExtents=marker.body->halfExtents=glm::vec3(.145f);
    marker.body->mass=10;
    Check(doc.SaveAs((root/"Scenes/Surf.judas").string(),error),error);
    Draft d;
    d.terrain=1;d.shape=Draft::Coastline;d.mode=Draft::Mode::Advanced;
    d.level=d.depth=1.5f;d.cell=.25f;d.bank=6;d.edge=2;d.runup=2;
    d.points={{3,-2},{3,2}};
    const auto before=scene;
    auto invalid=d;
    invalid.runup=3.2f;
    Check(!LakeBrush::Apply(invalid,c,error) && ScenesEqual(before,scene) &&
          error.find("run-up")!=std::string::npos,"run-up outside terrain accepted");
    Check(LakeBrush::Apply(d,c,error),error);
    const auto made=scene;
    doc.Undo();
    Check(ScenesEqual(before,scene),"surf undo");
    doc.Redo();
    Check(ScenesEqual(made,scene),"surf redo");
    doc.BeginEdit();
    auto &o=*scene.Find(d.water);
    o.name="Surf";
    auto &g=*o.fluidVolume;
    Check(g.countX==44 && g.countY==9 && g.fillHeight==1.5f && o.transform.position.x==-.5f,"run-up volume");
    g.color={.03f,.39f,.48f};g.opacity=1;
    // A physical wave tank, with the open sea port on the left and a dry
    // ramp on the right. Side walls are outside the simulated wet columns.
    auto box=[&](const char *name,glm::vec3 p,glm::vec3 half,glm::vec3 tint){
        auto &o=scene.CreateObject(name);
        auto &r=o.render.emplace();
        o.transform.position=p;
        r.halfExtents=half;r.color=tint;
        return o.id;
    };
    const glm::vec3 stone{.23f,.29f,.33f};
    box("Backing",{0,-.17f,0},{6.1f,.16f,2.14f},stone);
    box("Wave port",{-6.1f,1.125f,0},{.1f,1.125f,2.14f},stone);
    box("Ramp back",{6.1f,1.11f,0},{.1f,1.11f,2.14f},stone);
    // Keep a low lip on the camera side so the crest profile stays visible.
    box("Tank wall",{0,1.125f,-2.07f},{6,1.125f,.07f},stone);
    box("Front rim",{0,.68f,2.07f},{6,.68f,.07f},stone);
    auto side=box("Ramp side",{4.5f,1.52f,2.07f},{1.55f,.39f,.07f},stone);
    scene.Find(side)->transform.rotation=glm::angleAxis(std::atan(.25f),glm::vec3(0,0,1));
    for(int i=-5;i<=5;++i){
        auto ink=i==3?glm::vec3(1,.51f,.03f):glm::vec3(.9f,.93f,.92f);
        box("Metres", {float(i),2.26f,-2.07f},{.025f,.01f,.07f},ink);
        box("Gauge", {float(i),1.785f,-1.999f},{.025f,.465f,.008f},ink);
    }
    box("Deck",{0,-.63f,0},{25,.28f,26},{.12f,.16f,.19f});
    doc.CommitEdit();
    Check(doc.Save(error),error);
    if(!qualify)return;
    EditorDocument re;
    Check(re.Load(doc.Path(),error),error);
    EditorContext edit{re,project,panels,requests,host,assets};
    re.Select(d.water);
    Draft read;
    Check(LakeBrush::Load(read,edit,error),error);
    Check(read.runup==2 && read.shape==Draft::Coastline && read.points==d.points,"stale swash recipe");
    auto old=re.GetScene();
    read.runup=0;
    Check(LakeBrush::Apply(read,edit,error),error);
    auto& plain=*re.GetScene().Find(d.water)->fluidVolume;
    Check(plain.countX==36 && plain.countY==7 && plain.fillOutline==old.Find(d.water)->fluidVolume->fillOutline,"sea outline changed");
    re.Undo();
    Check(ScenesEqual(old,re.GetScene()),"incomplete apron undo");
    Study(*this,old,d.water,Trial::PulseAndTrain);
    auto pulse=Study(*this,old,d.water,Trial::Pulse);
    auto calm=Study(*this,old,d.water,Trial::Calm);
    auto flat=Study(*this,old,d.water,Trial::Flat);
    auto train=Study(*this,old,d.water,Trial::Train);
    Check(calm.front==35 && calm.crest<.01f && calm.lift<.05f && calm.shoalVelocity<.1f,"quiet coast");
    Check(pulse.atDeep>0 && pulse.atDeep<pulse.atShelf && pulse.atShelf<pulse.reached &&
          std::abs(flat.atDeep-pulse.atDeep)<3 && pulse.atShelf>flat.atShelf &&
          pulse.crest>flat.crest+.04f && pulse.steepness>flat.steepness*2,"shoaling control");
    Check(pulse.front>=38 && pulse.finalFront<=pulse.front-2 && pulse.runup>.2f &&
          pulse.lift>.2f && pulse.fall>.06f && pulse.shoalVelocity>.5f,"wave, run-up, recession and buoy");
    Check(train.front>=38 && train.lift>.2f && train.fastest<10,"continuous drive");
}
} // namespace WaterReview
