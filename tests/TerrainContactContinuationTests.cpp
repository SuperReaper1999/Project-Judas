#include "AssetDatabase.h"
#include "JobSystem.h"
#include "Project.h"
#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "SaveArchive.h"
#include "SceneSerialization.h"
#include "ScriptSystem.h"
#include "Simulation.h"
#include "WorldPersistence.h"
#include "fluid/GameWaterCoupling.h"
#include "fluid/GameWaterRuntime.h"
#include <filesystem>
#include <iostream>

namespace {
using Parts = std::map<std::string, SaveChunk>;
void Require(bool ok, const std::string &why) {
    if (!ok) throw std::runtime_error(why);
}
struct Sample {
    glm::vec3 position{}, velocity{}, spin{};
    glm::quat rotation{};
    float immersion = 0, impulse = 0;
    double quantity = 0;
    unsigned contacts = 0, generated = 0, enters = 0, stays = 0;
};
Sample Read(RuntimeWorld &w) {
    auto &p = w.Physics();
    auto h = w.RuntimeBody(4);
    auto pose = p.GetTransform(h);
    Sample s{pose.position, p.GetLinearVelocity(h), p.GetAngularVelocity(h), pose.rotation};
    auto *g = w.GridWater()->Find(10);
    Require(g && !g->AddedQuantity() && !g->RemovedQuantity(), "closed water");
    glm::vec3 centre;
    s.immersion = g->ImmersedBox(JudasWater::ReadBox(p,h,glm::vec3(.2f)), centre);
    s.quantity = g->Quantity();
    std::vector<PhysicsWorld::BodyContactSample> sample;
    Require(p.ReadBodyContactSample(h, sample), "contact overflow");
    for (auto &c : sample) {
        ++s.contacts;
        s.generated += w.LiveTerrain().OwnsGenerated(c.other);
        s.impulse += c.normalImpulse;
    }
    for (auto &e : p.LastStepTouchEvents()) if (e.a.id==h.id || e.b.id==h.id) {
        s.enters += e.phase==PhysicsWorld::TouchPhase::Enter;
        s.stays += e.phase==PhysicsWorld::TouchPhase::Stay;
    }
    return s;
}
void Step(RuntimeWorld &w, InputSystem &input) {
    w.AdvanceRuntimeTerrain();
    input.BeginFrame();
    input.BeginFixedStep();
    StepAuthoritativeWorld(w, input, 1.f/60);
}
struct Diff {
    float position=0, velocity=0, rotation=0, spin=0, immersion=0, impulse=0;
    double quantity=0;
    void Add(Sample a, Sample b) {
        position=std::max(position,glm::distance(a.position,b.position));
        velocity=std::max(velocity,glm::distance(a.velocity,b.velocity));
        rotation=std::max(rotation,std::min(glm::length(a.rotation-b.rotation),glm::length(a.rotation+b.rotation)));
        spin=std::max(spin,glm::distance(a.spin,b.spin));
        immersion=std::max(immersion,std::abs(a.immersion-b.immersion));
        impulse=std::max(impulse,std::abs(a.impulse-b.impulse));
        quantity=std::max(quantity,std::abs(a.quantity-b.quantity));
    }
    void Print() const {
        std::cout<<" m="<<position<<" v="<<velocity<<" dq="<<rotation<<" spin="<<spin
                 <<" immersion="<<immersion<<" impulse="<<impulse<<" m3="<<quantity;
    }
};
bool Restore(RuntimeWorld &w, ResourceManager &resources, const Parts &parts, std::string &error) {
    Scene saved;
    if(!WorldPersistence::SceneFrom(parts,saved,error) ||
       !w.Build(saved,&resources,error,nullptr,nullptr,true) ||
       !WorldPersistence::Prepare(w,error) || !WorldPersistence::Restore(w,parts,error)) return false;
    WorldPersistence::Published(w);
    return true;
}
// Construct the previous valid on-disk participant, which deliberately omitted
// all generated contacts. This is also the legacy-save compatibility control.
SaveChunk Legacy(RuntimeWorld &w) {
    SaveArchive a;
    auto id=[&](BodyHandle h){return w.EntityIdOfBody(h);};
    auto resolve=[&](uint64_t id){return w.RuntimeBody(id);};
    auto include=[&](BodyHandle h){return !w.LiveTerrain().OwnsGenerated(h);};
    w.Physics().PersistTouches(a,id,resolve,include);
    bool warm=w.Physics().PersistContactHistory(a,id,resolve,include);
    return {warm?3u:1u,std::move(a.bytes)};
}
void Run(Project &project,ResourceManager &resources,bool generated,bool wet,bool air) {
    Scene scene;
    std::string err;
    Require(LoadSceneFromFile(project.StartupScenePath(),scene,err),err);
    auto &grid=*scene.Find(10)->fluidVolume;
    scene.Find(10)->scripts.clear();
    scene.Find(4)->transform.position={2,air?12.f:.8f,0};
    grid.fillHeight=wet?1.5f:0.f;
    grid.fillOutline={{0,0},{3.2f,0},{3.2f,4},{0,4}};
    if(!generated){
        auto &ground=*scene.Find(1);
        ground.landscape.reset();
        ground.transform.position.y=-.8f;
        ground.body->halfExtents={8,1,8};
    }
    InputSystem input;
    Require(input.SetMap(project.Settings().input,err),err);
    RuntimeWorld live;
    live.ConfigureProject(project.Settings());
    Require(live.Build(scene,&resources,err),err);
    int snapshot=air?12:100;
    for(int i=0;i<snapshot;++i)Step(live,input);
    const auto at=Read(live);
    Parts parts;
    Require(WorldPersistence::Capture(live,parts,err),err);
    const auto old=Legacy(live);
    std::cout<<(generated?"terrain":"box")<<(wet?" wet":" dry")<<(air?" air":" supported")
             <<" contactVersion="<<parts.at("contacts").version<<" contacts="<<at.contacts
             <<" generated="<<at.generated<<" impulse="<<at.impulse<<" immersion="<<at.immersion<<"\n";
    Require(air?!at.contacts:at.contacts && bool(at.generated)==generated,"test did not establish initial contact state");
    auto &record=parts.at("contacts");
    Require(record.version==((generated&&!air)?5u:old.version),"unexpected contact schema");
    if (!generated || air) Require(record.data==old.data,"legacy participant changed");
    std::vector<Sample> trace;
    for(int i=0;i<(air?24:500);++i){Step(live,input);trace.push_back(Read(live));}
    live.Destroy();
    if (generated && wet && !air) {
        // Both collision pages under the marker belong to the same terrain.
        // Neither a stale cook, a missing owner nor a duplicated key may alias it.
        SaveArchive a(record.data);
        uint32_t layout=0,n=0;
        a(layout,n);
        Require(layout==3 && n>=3,"two pages and an ordinary body");
        std::vector<size_t> rows;
        for(unsigned i=0;i<n;++i){
            uint64_t owner=0;
            std::string page;
            auto offset=a.position;
            a(owner,page);
            if(!page.empty()){
                Require(owner==1 && page.size()==64,"landscape key");
                rows.push_back(offset);
            }
        }
        Require(rows.size()>=2,"chunk seam coverage");
        for(int bad=0;bad<4;++bad){
            auto broken=parts;
            auto &bytes=broken.at("contacts").data;
            if (bad==0) bytes[rows[0]+12]^=1;
            if (bad==1) bytes[rows[0]]=4;
            if (bad==2) bytes.replace(rows[1],76,bytes.substr(rows[0],76));
            if (bad==3) bytes.resize(rows[0]+10);
            RuntimeWorld damaged;
            damaged.ConfigureProject(project.Settings());
            std::string why;
            Require(!Restore(damaged,resources,broken,why) && !why.empty(),"accepted bad page");
            std::cout<<"  refused "<<why<<std::endl;
            damaged.Destroy();
        }
    }
    for(int variant=0;variant<(generated&&!air?3:1);++variant){
        auto save=parts;
        if(variant==1)save.at("contacts")=old;
        RuntimeWorld cold;
        cold.ConfigureProject(project.Settings());
        Require(Restore(cold,resources,save,err),err);
        if(variant==2)cold.Physics().ClearTouchHistory(); // leave warm rows intact
        const auto restored=Read(cold);
        Diff before;
        before.Add(at,restored);
        Require(before.position<1e-6f && before.velocity<1e-6f && before.quantity<1e-6 &&
                before.immersion<1e-6f,"state differs before first solve");
        Diff diff;
        for(unsigned i=0;i<trace.size();++i){
            Step(cold,input);
            auto actual=Read(cold);
            diff.Add(trace[i],actual);
            if(variant!=1){
                Require(trace[i].contacts==actual.contacts && trace[i].generated==actual.generated,
                        "restored support count differs");
                if(!variant)Require(trace[i].stays==actual.stays && trace[i].enters==actual.enters,
                                    "touch event restarted");
            }
            if(!i){
                std::cout<<"  "<<(variant==0?"current":variant==1?"legacy":"no touches")
                         <<" first stay="<<actual.stays<<" enter="<<actual.enters
                         <<" contacts="<<actual.contacts<<" expected="<<trace[i].contacts;
                diff.Print();
            }
        }
        std::cout<<" max";diff.Print();std::cout<<std::endl;
        Require(diff.quantity<1e-6,"water quantity diverged");
        if(variant!=1) Require(diff.position<1e-6f && diff.velocity<1e-6f && diff.rotation<1e-6f &&
                diff.spin<1e-6f && diff.impulse<1e-6f && diff.immersion<1e-6f,"lost support history");
        if(variant==1 && wet) Require(diff.position>.01f,"omission control no longer discriminates");
        cold.Destroy();
    }
}
}
int main(int argc,char **argv) try {
    const auto file=argc==2?std::filesystem::path(argv[1]):
        std::filesystem::path(__FILE__).parent_path().parent_path()/"projects/terrain_river_demo/terrain_river_demo.judasproj";
    Project project;
    std::string err;
    Require(project.Load(file.string(),err),err);
    AssetDatabase assets;
    assets.Scan(project.RootDir(),project.AssetsDir());
    JobSystem jobs(2);
    ResourceManager resources(nullptr,&assets,&jobs);
    for(bool generated:{true,false})
        for(bool wet:{true,false})Run(project,resources,generated,wet,false);
    Run(project,resources,true,true,true);
    resources.Shutdown();
    return 0;
} catch(const std::exception &e) {
    std::cerr<<"terrain continuation: "<<e.what()<<'\n';
    return 1;
}
