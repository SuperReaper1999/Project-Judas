#include "AssetDatabase.h"
#include "EngineHost.h"
#include "JobSystem.h"
#include "Project.h"
#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "SceneSerialization.h"
#include "ScriptSystem.h"
#include "Simulation.h"
#include "WorldPersistence.h"
#include "editor/EditorContext.h"
#include "editor/EditorDocument.h"
#include "editor/EditorPanels.h"
#include "editor/LakeBrush.h"
#include "editor/TerrainRevision.h"
#include "fluid/GameWaterCoupling.h"
#include "fluid/GameWaterSurface.h"
#include "fluid/GameWaterRuntime.h"
#include "terrain/TerrainAsset.h"
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace fs=std::filesystem;
namespace {
using Draft=LakeBrush::Draft;
void Check(bool ok,const std::string &message) {
    if(!ok) throw std::runtime_error(message);
}
struct Lab {
    fs::path root;
    std::string error;
    Project project;
    AssetDatabase assets;
    EngineHost host;
    EditorPanelState panels;
    EditorRequests requests;
    explicit Lab(fs::path p):root(std::move(p)){}
    void Load() {
        Check(project.Load((root/"WaterReview.judasproj").string(),error),error);
        assets.Scan(project.RootDir(),project.AssetsDir());
        Check(assets.Problems().empty(),"review asset catalog");
    }
    void Begin() {
        auto here=fs::path(__FILE__).parent_path();
        Check(fs::create_directories(root),"choose a new review folder");
        fs::copy(here/"water_review"/"Assets",root/"Assets",fs::copy_options::recursive);
        fs::copy_file(here/"water_review"/"WaterReview.judasproj",root/"WaterReview.judasproj");
        fs::copy(here.parent_path()/"projects/terrain_coast_demo/Assets/fonts",root/"Assets/fonts",
                 fs::copy_options::recursive);
        fs::create_directories(root/"Scenes");
        Load();
    }
    void Base(EditorContext &ctx,const TerrainV2::Source &dry,const std::string &name) {
        auto &scene=ctx.document.GetScene();
        auto &settings=scene.Settings();
        settings.name=name;
        settings.sunDirection={-.4f,.80f,.44f};
        settings.ambientColor={.25f,.29f,.34f};
        settings.backgroundColor={.49f,.73f,.88f};
        auto &land=scene.CreateObject("Beach / edit water here");
        land.body.emplace();
        land.render.emplace();
        land.render->color={1,1,1};
        land.landscape.emplace();
        TerrainRevision::Products base;
        Check(TerrainRevision::Cook(dry,ctx,base,"dry-",error),error);
        TerrainRevision::Install(&land,base);
        auto &gravity=scene.CreateObject("Gravity").gravity.emplace();
        gravity.kind=SceneGravityKind::Uniform;
        gravity.regionRadius=10000;
        auto &player=scene.CreateObject("Swimmer");
        player.transform.position={5.65f,4.f,0};
        player.characterMotor.emplace();
        player.ui=SceneUIComponent{"c0ac0000000000000000000000000005","review"};
        player.scripts.push_back({1,"c0ac0000000000000000000000000004",true,"{}"});
        auto &marker=scene.CreateObject("Floating marker");
        marker.transform.position={2,2.5f,3};
        marker.render.emplace();
        marker.render->color={.95f,.055f,.015f};
        marker.body.emplace();
        marker.body->motion=SceneBodyMotion::Dynamic;
        marker.body->friction=.9f;
        marker.body->restitution=0;
        marker.render->halfExtents=marker.body->halfExtents=glm::vec3(.2f);
        marker.body->mass=22;
        Check(ctx.document.SaveAs((root/"Scenes"/(name+".judas")).string(),error),error);
    }
    // A finite tidal pool. Meet the authored terrain at its outer edge,
    // so the gate is using the brush bed alone for its static samples.
    void Breakwater(Scene &scene) {
        auto box=[&](const char *name,glm::vec3 center,glm::vec3 half,glm::vec3 colour,
                     bool solid=true) -> SceneObject& {
            auto &o=scene.CreateObject(name);
            o.transform.position=center;
            auto &r=o.render.emplace();
            r.halfExtents=half;
            r.color=colour;
            if(solid)o.body.emplace().halfExtents=half;
            return o;
        };
        const glm::vec3 stone{.25f,.29f,.31f};
        box("Tide gate",{-8.4f,1.5f,0},{.4f,1.5f,8.7f},stone);
        box("Dune rim",{8.4f,2.3f,0},{.4f,2.3f,8.7f},stone);
        box("Shelf foundation",{0,-.31f,0},{21,.3f,22},stone,false);
        for(float sign:{-1.f,1.f}){
            box("Retaining wall",{0,1.65f,8.4f*sign},{8.12f,1.65f,.4f},stone);
            box("Gauge",{-7.966f,2.36f,3.6f*sign},{.032f,.85f,.13f},{.09f,.13f,.16f},false);
            for(int j=0;j<=7;++j)
                box("20 cm",{-7.93f,1.6f+j*.2f,3.6f*sign},{.004f,.04f,.115f},
                    j==4?glm::vec3(1,.28f,.06f):glm::vec3(.93f,.91f,.81f),false);
            for(int j=0;j<7;++j){
                float x=2.f*j-7,top=3.55f+.44f*std::cos(3.1f*j+sign);
                auto &b=box("Headland",{x,top-1.5f,sign*10.5f},{1.65f,1.6f,1.6f},
                            stone*(1.3f+.38f*std::sin(float(j))),false);
                b.transform.rotation=glm::quat(glm::vec3(.14f*sign,.18f*sign,.36f*std::cos(5.f*j)));
            }
            for(int j=0;j<5;++j){
                float height=2.f+std::sin(4.2f*j+sign);
                auto &hill=box("Outer rocks",{-14.f-j,1.f,sign*(3.8f+3*j)},
                               {3.f,height,3.9f},stone*(1.03f+.24f*j),false);
                hill.transform.rotation=glm::quat(glm::vec3(.26f*sign,.39f,-.27f+.08f*j));
            }
        }
    }
    void Beach() {
        EditorDocument doc;
        EditorContext c{doc,project,panels,requests,host,assets};
        auto dry=TerrainV2::Create(33,33,.5f);
        dry.bottom=-4;dry.top=8;
        dry.layerColours={{{.66f,.47f,.27f},{.38f,.25f,.16f},{.13f,.21f,.14f},{.28f,.29f,.25f}}};
        for(unsigned i=0;i<dry.heights.size();++i){
            float x=.5f*(i%33)-8,z=.5f*(i/33)-8;
            float rim=glm::smoothstep(3.5f,7.f,x);
            float pattern=.5f+.25f*std::sin(1.7f*z+.3f*x)+.22f*std::cos(3.7f*x-1.3f*z);
            dry.heights[i]=2.88f+rim*(.15f+std::abs(z)*.16f*pattern);
            float dark=.28f*pattern+.4f*glm::smoothstep(0.f,5.f,-x);
            float dune=rim*pattern;
            dry.weights[i]={(1-dark)*(1-dune),dark*(1-dune),dune,0};
        }
        Base(c,dry,"Beach");
        auto before=doc.GetScene();
        Draft d;
        d.terrain=1;d.shape=Draft::Coastline;d.mode=Draft::Mode::Advanced;
        d.level=d.depth=2.4f;d.cell=.4f;d.bank=7;d.shelf=2.5f;d.edge=2;
        d.points={{4,-8},{3,-5},{1.5f,-2},{2,0},{3.5f,3},{3,5},{4,8}};
        Draft bad=d;
        bad.shelf=bad.bank;
        Check(!LakeBrush::Apply(bad,c,error) && ScenesEqual(before,doc.GetScene()) &&
              error.find("shelf")!=std::string::npos,"invalid shelf mutated the scene");
        Check(LakeBrush::Apply(d,c,error),error);
        auto after=doc.GetScene();
        Check(d.water && doc.CanUndo() && doc.IsDirty(),"missing bed edit");
        doc.Undo();
        Check(ScenesEqual(before,doc.GetScene()) && doc.CanRedo(),"incomplete beach undo");
        doc.Redo();
        Check(ScenesEqual(after,doc.GetScene()),"incomplete beach redo");
        doc.BeginEdit();
        auto &owner=*doc.GetScene().Find(d.water);
        owner.name="Tidal inlet";
        owner.fluidVolume->color={.014f,.185f,.24f};
        owner.fluidVolume->opacity=1;
        Breakwater(doc.GetScene());
        doc.CommitEdit();
        Check(doc.Save(error),error);
        EditorDocument reopened;
        Check(reopened.Load(doc.Path(),error),error);
        EditorContext active{reopened,project,panels,requests,host,assets};
        reopened.Select(d.reaches.back());
        Draft saved;
        Check(LakeBrush::Load(saved,active,error),error);
        Check(saved.water==d.water && saved.mode==d.mode && saved.points==d.points &&
              saved.shelf==d.shelf && saved.revision==d.revision,"shelf recipe round trip");
        TerrainV2::Source bed;
        Check(TerrainV2::LoadAsset(assets.Find(saved.revision)->path,bed,error),error);
        for(auto [x,y]:std::vector<std::pair<int,float>>{{2,2.4f},{0,2.08f},{-5,0}}){
            auto height=bed.heights[16*33+16+2*x];
            Check(std::abs(height-y)<1e-5f,"shelf and offshore depth");
        }
        // Re-edit the saved body, switch modes, then return to the saved
        // source. Undo must cover both the collider and the water owner.
        const auto savedScene=reopened.GetScene();
        saved.mode=Draft::Mode::Basic;
        saved.shelf=0;
        Check(LakeBrush::Apply(saved,active,error),error);
        Check(saved.water==d.water && reopened.GetScene().Find(saved.water)->basicWater &&
              saved.revision!=d.revision,"shelf removal or mode change failed");
        reopened.Undo();
        Check(ScenesEqual(savedScene,reopened.GetScene()),"reopened edit left a stale bed");
    }
};

void Walk(Lab &lab) {
    Scene scene;
    std::string error;
    Check(LoadSceneFromFile(lab.project.StartupScenePath(),scene,error),error);
    EntityId water=0;
    for(auto &o:scene.Objects())if(o.fluidVolume)water=o.id;
    Check(water,"no grid");
    JobSystem jobs(2);
    ResourceManager resources(nullptr,&lab.assets,&jobs);
    RuntimeWorld world;
    world.ConfigureProject(lab.project.Settings());
    Check(world.Build(scene,&resources,error),error);
    InputSystem input;
    Check(input.SetMap(lab.project.Settings().input,error),error);
    auto *g=world.GridWater()->Find(water);
    Check(g,"missing beach");
    auto initial=g->Quantity();
    auto *m=world.RuntimeCharacter(3);
    Check(m,"missing swimmer");
    int dry=0,wade=0,swim=0,ground=0,refloat=0,returned=0;
    float groundedY=0,highest=0;
    double peak=0;
    const glm::vec3 witness{.2f,2.25f,0};
    for(int i=0;i<2390;++i){
        input.BeginFrame();
        input.SetPhysical("key:W",i>=40 && i<255);
        input.SetPhysical("key:Space",i>=201 && i<254);
        input.SetPhysical("key:S",i>=270 && i<490);
        input.SetPhysical("key:L",i==370);
        input.SetPhysical("key:H",i==875);
        input.BeginFixedStep();
        StepAuthoritativeWorld(world,input,1.f/60);
        auto h=world.RuntimeBody(4);
        auto body=world.Physics().GetTransform(h).position;
        std::vector<PhysicsWorld::BodyContactSample> contacts;
        Check(world.Physics().ReadBodyContactSample(h,contacts),"cannot query float");
        glm::vec3 centre;
        float volume=g->ImmersedBox(JudasWater::ReadBox(world.Physics(),h,glm::vec3(.2f)),centre);
        peak=std::max(peak,g->Stats().maximumSpeed);
        float load=0;
        for(auto &contact:contacts)
            if(world.LiveTerrain().OwnerOf(contact.other)==1) load+=60*contact.normalImpulse;
        if(i==20 || i==840 || i==1900){
            auto field=JudasWater::BuildSurfaceField(*g);
            auto p=g->ToLocal(witness);
            auto visible=field.At(p.x,p.z,p.y);
            bool wet=g->WetPoint(witness);
            std::cout<<"tide "<<i<<" wet="<<wet<<" height="<<visible.height<<" coverage="<<visible.coverage<<'\n';
            Check(wet==(i!=840) && (visible.coverage>0 && visible.height>p.y)==wet,
                  "drawn surface and occupancy disagree on the shelf");
        }
        auto swimSample=world.SampleWater(m->position,{0,1,0},.6f,.3f);
        bool supported=m->result.supported;
        float depth=swimSample.immersion;
        if(i<40 && supported && depth==0)++dry;
        if(i<255 && supported && depth>.04f)++wade;
        if(i<270 && !supported && depth>.6f)++swim;
        if(i>510 && supported && depth==0 && m->position.x>2.5f)++returned;
        // A stranded float can remain partially immersed. Require the
        // actual terrain to carry at least one third of its weight.
        if(i>640 && i<875 && load>world.Physics().GetMass(h)*9.81f/3 &&
           std::abs(world.Physics().GetLinearVelocity(h).y)<.01f){
            ++ground;
            groundedY=body.y;
        }
        if(i>980 && ground && contacts.empty() && volume>.01f && body.y>groundedY+.2f){
            ++refloat;
            highest=std::max(highest,body.y);
        }
        if(i%300==0)std::cout<<"tick="<<i<<" x="<<m->position.x<<" y="<<m->position.y<<" support="<<supported
            <<" immersed="<<depth<<" float="<<body.x<<","<<body.y<<","<<body.z<<" m3="<<volume
            <<" supportRows="<<contacts.size()<<" wet="<<g->WetPoint(witness)<<" N="<<load<<" total="<<g->Quantity()<<'\n';
        Check(std::abs(g->Quantity()-initial-g->AddedQuantity()+g->RemovedQuantity())<1e-6,"beach ledger");
    }
    Check(world.GridWater()->Error().empty(),"coast simulation paused");
    Check(world.Scripts()->Diagnostics().empty(),"script diagnostics");
    std::cout<<"beach dry="<<dry<<" wade="<<wade<<" swim="<<swim<<" ground="<<ground<<" refloat="<<refloat<<" floatY="<<groundedY<<" -> "<<highest<<" peak="<<peak<<" returned="<<returned<<'\n';
    world.Destroy();
    resources.Shutdown();
    Check(dry>=30 && wade>=25 && swim>=25 && returned>100 && ground>90 && refloat>45 && peak<10,"expected dry, wading, swimming, grounding and refloating");
}
}

int main(int argc,char **argv) try {
    if(argc!=1 && (argc!=3 || (std::string(argv[1])!="--create" && std::string(argv[1])!="--walk")))
        throw std::runtime_error("usage: judas_water_review_tests [--create NEW_DIR | --walk DIR]");
    auto root=argc==3?fs::absolute(argv[2]):fs::temp_directory_path()/
        ("judas-water-review-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Lab lab(root);
    if(argc==1 || std::string(argv[1])=="--create"){
        lab.Begin();
        lab.Beach();
        if(argc==3)return 0;
    }else lab.Load();
    Walk(lab);
    if(argc==1)fs::remove_all(root);
    return 0;
} catch (const std::exception &error) {
    std::cerr<<"Water Review: "<<error.what()<<'\n';
    return 1;
}
