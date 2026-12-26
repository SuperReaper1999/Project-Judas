#include "AssetDatabase.h"
#include "Project.h"
#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "ScriptSystem.h"
#include "Simulation.h"
#include "WorldPersistence.h"
#include "SaveStorage.h"
#include "../third_party/nlohmann/json.hpp"
#include "fluid/GameWaterRuntime.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
using Json = nlohmann::json;
int WaveProof(const std::string &mode, const std::filesystem::path &root) {
    namespace fs = std::filesystem;
    int failures = 0;
    auto check = [&](bool ok, const std::string &message) {
        if (!ok) { ++failures; std::cerr << "FAIL wave: " << message << '\n'; }
    };
    const bool read = mode == "--wave-read";
    fs::create_directories(root / "Assets");
    const auto path = root / "Assets/wave.js";
    if (!read) {
        std::ofstream file(path);
        file << R"JS(import {world} from 'judas';
export const properties={enabled:{type:'boolean',default:true}};
export default class {
 constructor({entity,properties}){this.entity=entity;this.enabled=properties.enabled;this.state={phase:0,steps:0};}
 fixedUpdate(dt){
  this.state.lastPhase=this.state.phase;
  if(this.enabled){this.entity.gridWater.driveWave({x:-3.25,y:1,z:0},{x:15000,y:0,z:0},1,this.state.phase,dt,.8);}
  this.state.phase=(this.state.phase+dt)%1;this.state.steps++;
 }
})JS";
    }
    AssetDatabase assets; assets.Scan(root.string(), (root / "Assets").string());
    std::string error; AssetRecord record;
    if (read) {
        const auto *found = assets.FindByRelativePath("Assets/wave.js");
        check(found != nullptr, "rediscover script after process restart");
        if (!found) return 1;
        record = *found;
    } else if (!assets.Track(path.string(), record, error)) {
        check(false, "track script: " + error); return 1;
    }
    ResourceManager resources(nullptr, &assets);
    auto sceneFor = [&](bool enabled) {
        Scene scene;
        auto &gravity = scene.CreateObject("Gravity"); gravity.gravity = SceneGravityComponent{};
        gravity.gravity->kind = SceneGravityKind::Uniform; gravity.gravity->regionRadius = 10000;
        auto &floatBody = scene.CreateObject("Float"); floatBody.transform.position = {1.75f, 1.5f, 0};
        floatBody.body = SceneBodyComponent{}; floatBody.body->motion = SceneBodyMotion::Dynamic;
        floatBody.body->halfExtents = glm::vec3(.2f); floatBody.body->mass = 32;
        auto &water = scene.CreateObject("Water"); water.fluidVolume = SceneFluidVolumeComponent{};
        auto &f = *water.fluidVolume; f.spacing = .5f; f.countX = 16; f.countY = 6;
        f.countZ = 4; f.fillHeight = 1.5f;
        water.scripts.push_back({1, record.id, true, enabled ? "{\"enabled\":true}" : "{\"enabled\":false}"});
        return scene;
    };
    auto scene = sceneFor(true);
    EntityId waterId = 0, bodyId = 0;
    for (const auto &o : scene.Objects()) { if (o.name == "Water") waterId = o.id; if (o.name == "Float") bodyId = o.id; }
    ProjectSettings project; project.advancedFluidDynamics = true;
    RuntimeWorld wave; wave.ConfigureProject(project);
    GameSnapshot snapshot;
    bool built = false;
    if (read) {
        std::ifstream file(root / "wave.snapshot", std::ios::binary);
        std::string bytes{std::istreambuf_iterator<char>(file), {}};
        Scene saved;
        built = DecodeGameSnapshot(bytes, snapshot, error) && WorldPersistence::SceneFrom(snapshot.participants, saved, error) &&
                wave.Build(saved, &resources, error, nullptr, nullptr, true) &&
                WorldPersistence::Prepare(wave, error) && WorldPersistence::Restore(wave, snapshot.participants, error);
    } else built = wave.Build(scene, &resources, error);
    check(built, "build or restore authoritative world: " + error);
    if (!built) return 1;
    InputSystem input;
    auto tick = [&](RuntimeWorld &w, int count) {
        for (int i=0; i<count; ++i) { input.BeginFixedStep(); StepAuthoritativeWorld(w, input, 1.f/60); }
    };
    auto verify = [&](RuntimeWorld &w) {
        auto *service = w.GridWater();
        check(service && service->Error().empty(), "solver advances: " + (service ? service->Error() : "missing water"));
        check(w.Scripts() && w.Scripts()->Diagnostics().empty(), "JudasJS callbacks are fault-free");
    };
    auto state = [&](RuntimeWorld &w) { auto values=w.Scripts()->Capture(); return values.empty() ? Json::object() : Json::parse(values[0].json); };
    auto height = [&](RuntimeWorld &w) { float h=0; w.GridWater()->Find(waterId)->Surface(11,2,h); return h; };
    auto position = [&](RuntimeWorld &w) { return w.Physics().GetTransform(w.RuntimeBody(bodyId)).position; };
    if (read) {
        tick(wave,1);
        auto first=state(wave);
        check(first.value("steps",0)==37 && std::abs(first.value("lastPhase",0.)-.6)<1e-5,
              "first resumed callback receives the saved nonzero phase");
        tick(wave,29); verify(wave);
        const auto expected=Json::parse(snapshot.metadata), actual=state(wave);
        const auto p=position(wave);
        check(actual.value("steps",0)==66 && std::abs(actual.value("phase",0.)-expected.at("phase").get<double>())<1e-7,
              "phase advances from saved value across process restart");
        check(std::abs(height(wave)-expected.at("height").get<double>())<1e-4 &&
              glm::length(p-glm::vec3(expected["x"].get<float>(),expected["y"].get<float>(),expected["z"].get<float>()))<1e-3f &&
              std::abs(wave.GridWater()->Find(waterId)->Quantity()-expected.at("quantity").get<double>())<1e-7,
              "cold continuation matches uninterrupted physical water and body");
    } else {
        auto quietScene=sceneFor(false); RuntimeWorld quiet; quiet.ConfigureProject(project);
        if (!quiet.Build(quietScene,&resources,error)) { check(false,"control world builds: "+error); return 1; }
        const double initial=wave.GridWater()->Find(waterId)->Quantity();
        float maxBodyDifference=0, maxHeightDifference=0;
        for (int i=0;i<120;++i) {
            tick(wave,1); tick(quiet,1);
            maxBodyDifference=std::max(maxBodyDifference,glm::length(position(wave)-position(quiet)));
            maxHeightDifference=std::max(maxHeightDifference,std::abs(height(wave)-height(quiet)));
            if (i==35 && mode=="--wave-write") {
                snapshot.project="wave-proof"; snapshot.scene="pool"; snapshot.content=std::string(64,'a');
                check(WorldPersistence::Capture(wave,snapshot.participants,error),"capture wave and script: "+error);
            }
            if (i==65 && mode=="--wave-write") {
                const auto p=position(wave); const auto s=state(wave);
                snapshot.metadata=Json{{"phase",s.at("phase")},{"height",height(wave)},
                    {"x",p.x},{"y",p.y},{"z",p.z},{"quantity",wave.GridWater()->Find(waterId)->Quantity()}}.dump();
                std::ofstream out(root / "wave.snapshot",std::ios::binary); out << EncodeGameSnapshot(snapshot);
                check(bool(out),"write process-cold fixture");
            }
        }
        verify(wave); verify(quiet);
        std::cout << "wave max height difference=" << maxHeightDifference << " body displacement difference=" << maxBodyDifference << '\n';
        check(maxHeightDifference > .001f && maxBodyDifference > .001f, "driven water changes distant height and a real dynamic floating body");
        check(std::abs(wave.GridWater()->Find(waterId)->Quantity()-initial)<1e-6, "driven closed water conserves inventory");
        quiet.Destroy();
    }
    wave.Destroy(); resources.Shutdown();
    std::cout << "wave integration failures=" << failures << '\n'; return failures ? 1 : 0;
}
}

namespace {
using Json = nlohmann::json;
int CoastalProof(const std::string &mode, const std::filesystem::path &root) {
    namespace fs = std::filesystem;
    int failures = 0;
    auto check = [&](bool ok, const std::string &message) {
        if (!ok) { ++failures; std::cerr << "FAIL coast: " << message << '\n'; }
    };
    const bool read = mode == "--coast-read";
    fs::create_directories(root / "Assets");
    const auto path = root / "Assets/coast.js";
    if (!read) {
        std::ofstream file(path);
        file << R"JS(import {world} from 'judas';
export const properties={enabled:{type:'boolean',default:true}};
export default class {
 constructor({entity,properties}){this.entity=entity;this.enabled=properties.enabled;this.state={steps:0};}
 start(){let rejected=false;try{this.entity.gridWater.setSeaLevel(2);}catch(_){rejected=true;}
  if(!rejected)throw Error('sea level outside fixedUpdate');}
 fixedUpdate(){
  const water=this.entity.gridWater;
  if(this.enabled && this.state.steps===0){
   if(water.state.seaLevel!==.5||water.state.seaLevelControlled||!water.setSeaLevel(1))throw Error('raise target');
   if(water.state.seaLevel!==1||!water.state.seaLevelControlled)throw Error('read target');
   if(!water.setSeaLevel(null)||water.state.seaLevel!==.5||water.state.seaLevelControlled||!water.setSeaLevel(1))throw Error('reset target');
   for(const bad of [-1,4,NaN,Infinity,'1']){let rejected=false;try{water.setSeaLevel(bad);}catch(_){rejected=true;}if(!rejected)throw Error('bad level');}
   water.setSimulationSuspended(true);
  }
  if(this.enabled && this.state.steps===180 && !water.setSeaLevel(.2))throw Error('lower target');
  this.state.steps++;
 }
})JS";
    }
    AssetDatabase assets; assets.Scan(root.string(), (root / "Assets").string());
    std::string error; AssetRecord record;
    if (read) {
        const auto *found = assets.FindByRelativePath("Assets/coast.js");
        check(found != nullptr, "rediscover script after process restart");
        if (!found) return 1;
        record = *found;
    } else if (!assets.Track(path.string(), record, error)) {
        check(false, "track script: " + error); return 1;
    }
    ResourceManager resources(nullptr, &assets);
    auto sceneFor = [&](bool enabled) {
        Scene scene;
        auto &gravity = scene.CreateObject("Gravity"); gravity.gravity = SceneGravityComponent{};
        gravity.gravity->kind = SceneGravityKind::Uniform; gravity.gravity->regionRadius = 10000;
        auto &floor = scene.CreateObject("Floor"); floor.transform.position = {0,-.2f,0};
        floor.body = SceneBodyComponent{}; floor.body->halfExtents = {4.2f,.2f,1.2f};
        auto &body = scene.CreateObject("Float"); body.transform.position = {-2.75f, .5f, 0};
        body.body = SceneBodyComponent{}; body.body->motion = SceneBodyMotion::Dynamic;
        body.body->halfExtents = glm::vec3(.2f); body.body->mass = 32;
        auto &water = scene.CreateObject("Coast"); water.fluidVolume = SceneFluidVolumeComponent{};
        auto &f = *water.fluidVolume; f.spacing = .5f; f.countX = 16; f.countY = 6;
        f.countZ = 4; f.fillHeight = .5f; f.seaEdge = 2;
        f.fillOutline = {{0,0},{1.5f,0},{1.5f,2},{0,2}};
        water.scripts.push_back({1, record.id, true, enabled ? "{\"enabled\":true}" : "{\"enabled\":false}"});
        auto &inland = scene.CreateObject("Inland"); inland.transform.position = {20,0,0};
        inland.fluidVolume = SceneFluidVolumeComponent{};
        auto &i = *inland.fluidVolume; i.spacing = .5f; i.countX = i.countY = i.countZ = 4; i.fillHeight = .5f;
        return scene;
    };
    auto scene = sceneFor(true);
    EntityId waterId = 0, bodyId = 0, inlandId = 0;
    for (const auto &o : scene.Objects()) {
        if (o.name == "Coast") waterId = o.id;
        if (o.name == "Float") bodyId = o.id;
        if (o.name == "Inland") inlandId = o.id;
    }
    ProjectSettings project; project.advancedFluidDynamics = true;
    RuntimeWorld coast; coast.ConfigureProject(project);
    GameSnapshot snapshot;
    bool built = false;
    if (read) {
        std::ifstream file(root / "coast.snapshot", std::ios::binary);
        std::string bytes{std::istreambuf_iterator<char>(file), {}};
        Scene saved;
        built = DecodeGameSnapshot(bytes, snapshot, error) && WorldPersistence::SceneFrom(snapshot.participants, saved, error) &&
                coast.Build(saved, &resources, error, nullptr, nullptr, true) &&
                WorldPersistence::Prepare(coast, error) && WorldPersistence::Restore(coast, snapshot.participants, error);
    } else built = coast.Build(scene, &resources, error);
    check(built, "build or restore authoritative world: " + error);
    if (!built) return 1;
    InputSystem input;
    if (!read) coast.UpdateScripts(&input, 1.f/60);
    auto tick = [&](RuntimeWorld &w, int count) {
        for (int i=0; i<count; ++i) { input.BeginFixedStep(); StepAuthoritativeWorld(w, input, 1.f/60); }
    };
    auto verify = [&](RuntimeWorld &w) {
        check(w.GridWater() && w.GridWater()->Error().empty(), "water solver advances");
        if (w.Scripts()) for (const auto &d : w.Scripts()->Diagnostics()) std::cerr << d.message << '\n';
        check(w.Scripts() && w.Scripts()->Diagnostics().empty(), "JudasJS callbacks are fault-free");
    };
    auto state = [&](RuntimeWorld &w) { auto values=w.Scripts()->Capture(); return values.empty() ? Json::object() : Json::parse(values[0].json); };
    auto grid = [&](RuntimeWorld &w) { return w.GridWater()->Find(waterId); };
    auto position = [&](RuntimeWorld &w) { return w.Physics().GetTransform(w.RuntimeBody(bodyId)).position; };
    auto surface = [&](RuntimeWorld &w) { float h=0; grid(w)->Surface(2,2,h); return h; };
    auto level = [&](RuntimeWorld &w) { float v=0, maximum=0; bool controlled=false;
        const bool available=w.GridWater()->SeaLevel(waterId,v,controlled,maximum);
        return std::pair<float,bool>{available?v:-1,controlled}; };
    if (read) {
        const auto savedLevel=level(coast);
        check(savedLevel.second && savedLevel.first==1.f, "restore active target before resumed simulation");
        tick(coast,1);
        check(state(coast).value("steps",0)==61 && level(coast).first==1.f, "restored script and native target continue");
        tick(coast,29); verify(coast);
        const auto expected=Json::parse(snapshot.metadata); const auto p=position(coast); const auto *g=grid(coast);
        check(state(coast).value("steps",0)==90 && std::abs(surface(coast)-expected.at("height").get<double>())<1e-4 &&
              glm::length(p-glm::vec3(expected["x"].get<float>(),expected["y"].get<float>(),expected["z"].get<float>()))<1e-3f &&
              std::abs(g->Quantity()-expected.at("quantity").get<double>())<1e-7 &&
              std::abs(g->AddedQuantity()-expected.at("added").get<double>())<1e-7 &&
              std::abs(g->RemovedQuantity()-expected.at("removed").get<double>())<1e-7,
              "cold target, signed receipts, water and float match uninterrupted continuation");
    } else {
        auto quietScene=sceneFor(false); RuntimeWorld quiet; quiet.ConfigureProject(project);
        if (!quiet.Build(quietScene,&resources,error)) { check(false,"control world builds: "+error); return 1; }
        quiet.UpdateScripts(&input, 1.f/60);
        const auto *initialGrid=grid(coast); const double initial=initialGrid->Quantity();
        const auto inlandBefore=coast.GridWater()->Find(inlandId)->Quantity();
        check(!coast.GridWater()->SetSeaLevel(inlandId,1.f), "closed inland region rejects sea control");
        float h=0, maximum=0; bool controlled=false;
        check(!coast.GridWater()->SeaLevel(inlandId,h,controlled,maximum), "closed inland region exposes no sea level");
        std::map<std::string,SaveChunk> legacy;
        const bool capturedLegacy=WorldPersistence::Capture(coast,legacy,error);
        check(capturedLegacy && legacy.count("grid-water") && legacy.at("grid-water").version==1,
              "uncontrolled saves keep the legacy participant version: " + error);
        if (capturedLegacy) {
            Scene legacyScene; RuntimeWorld legacyWorld; legacyWorld.ConfigureProject(project);
            const bool legacyOkay=WorldPersistence::SceneFrom(legacy,legacyScene,error) &&
                legacyWorld.Build(legacyScene,&resources,error,nullptr,nullptr,true) &&
                WorldPersistence::Prepare(legacyWorld,error) && WorldPersistence::Restore(legacyWorld,legacy,error);
            check(legacyOkay && !level(legacyWorld).second && level(legacyWorld).first==.5f,
                  "legacy coastal save restores its authored level: " + error);
            legacyWorld.Destroy();
        }
        float maxBodyDifference=0, maxSurfaceDifference=0, maxImmersionDifference=0;
        int maxChangedWet=0;
        float maxBodySpeed=0, minBodyY=100, maxBodyY=-100;
        double addedAtHigh=0, removedAtHigh=0;
        float surfaceAtHigh=0; bool wetAtHigh=false;
        for (int i=0;i<300;++i) {
            tick(coast,1); tick(quiet,1);
            const auto bodyPosition=position(coast);
            minBodyY=std::min(minBodyY,bodyPosition.y); maxBodyY=std::max(maxBodyY,bodyPosition.y);
            maxBodySpeed=std::max(maxBodySpeed,glm::length(coast.Physics().GetLinearVelocity(coast.RuntimeBody(bodyId))));
            if(i<180){
                maxBodyDifference=std::max(maxBodyDifference,glm::length(position(coast)-position(quiet)));
                maxSurfaceDifference=std::max(maxSurfaceDifference,std::abs(surface(coast)-surface(quiet)));
                int changedWet=0;
                for (float x : {-3.75f,-3.25f,-2.75f,-2.25f,-1.75f,-1.25f})
                    for (float y : {.6f,.8f,1.f}) {
                        const glm::vec3 point{x,y,.65f};
                        changedWet += grid(coast)->WetPoint(point) != grid(quiet)->WetPoint(point);
                        const auto a=coast.SampleWater(point,{0,1,0},.1f,.12f).immersion;
                        const auto b=quiet.SampleWater(point,{0,1,0},.1f,.12f).immersion;
                        maxImmersionDifference=std::max(maxImmersionDifference,std::abs(a-b));
                    }
                maxChangedWet=std::max(maxChangedWet,changedWet);
            }
            if (i==59 && mode=="--coast-write") {
                snapshot.project="coast-proof"; snapshot.scene="coast"; snapshot.content=std::string(64,'a');
                check(WorldPersistence::Capture(coast,snapshot.participants,error) && snapshot.participants.at("grid-water").version==2,
                      "capture active coastal target in versioned participant: "+error);
            }
            if (i==89 && mode=="--coast-write") {
                const auto p=position(coast); const auto *g=grid(coast);
                snapshot.metadata=Json{{"height",surface(coast)},{"x",p.x},{"y",p.y},{"z",p.z},
                    {"quantity",g->Quantity()},{"added",g->AddedQuantity()},{"removed",g->RemovedQuantity()}}.dump();
                std::ofstream out(root / "coast.snapshot",std::ios::binary); out << EncodeGameSnapshot(snapshot);
                check(bool(out),"write process-cold fixture");
            }
            if (i==179) {
                addedAtHigh=grid(coast)->AddedQuantity(); removedAtHigh=grid(coast)->RemovedQuantity();
                surfaceAtHigh=surface(coast); wetAtHigh=grid(coast)->WetPoint({-3.75f,.6f,.65f});
            }
        }
        verify(coast); verify(quiet);
        const auto *g=grid(coast);
        std::cout << "coast surface=" << maxSurfaceDifference << " immersion=" << maxImmersionDifference
                  << " wet witnesses=" << maxChangedWet << " high/low surface=" << surfaceAtHigh << "/" << surface(coast)
                  << " high/low wet=" << wetAtHigh << "/" << g->WetPoint({-3.75f,.6f,.65f}) << " body=" << maxBodyDifference
                  << " body y=[" << minBodyY << "," << maxBodyY << "] max speed=" << maxBodySpeed << " high added=" << addedAtHigh
                  << " final removed=" << g->RemovedQuantity() << '\n';
        check(addedAtHigh > .01 && g->RemovedQuantity() > removedAtHigh + .01,
              "rising and falling targets produce real inflow and outflow receipts");
        check(maxSurfaceDifference > .01f && maxChangedWet > 0 && maxBodyDifference > .01f,
              "coastal target changes physical height, wet extent and dynamic body");
        check(surfaceAtHigh > surface(coast) + .02f && wetAtHigh && !g->WetPoint({-3.75f,.6f,.65f}),
              "lowering the target recedes physical surface and wet extent");
        check(std::abs(g->Quantity()-(initial+g->AddedQuantity()-g->RemovedQuantity()))<1e-6,
              "signed receipts reconcile the closed grid inventory");
        check(std::abs(coast.GridWater()->Find(inlandId)->Quantity()-inlandBefore)<1e-8,
              "inland grid remains closed and conserved");
        check(level(coast).second && std::abs(level(coast).first-.2f)<1e-6f, "lower target remains controlled");
        check(coast.GridWater()->SetSeaLevel(waterId,std::nullopt) && !level(coast).second && level(coast).first==.5f,
              "clear returns to authored fixed level");
        quiet.Destroy();
    }
    coast.Destroy(); resources.Shutdown();
    std::cout << "coastal integration failures=" << failures << '\n'; return failures ? 1 : 0;
}
}


int main(int argc, char **argv) {
    if (argc == 3 && (std::string(argv[1]) == "--wave-write" || std::string(argv[1]) == "--wave-read"))
        return WaveProof(argv[1], std::filesystem::absolute(argv[2]));
    if (argc == 3 && (std::string(argv[1]) == "--coast-write" || std::string(argv[1]) == "--coast-read"))
        return CoastalProof(argv[1], std::filesystem::absolute(argv[2]));
    namespace fs = std::filesystem;
    int checks = 0, failures = 0;
    auto check = [&](bool value, const std::string &message) {
        ++checks;
        if (!value) {
            ++failures;
            std::cerr << "FAIL " << message << '\n';
        }
    };

    const auto root = fs::temp_directory_path() /
                      ("judas-water-script-" +
                       std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root / "Assets");
    const auto path = root / "Assets/water.js";
    {
        std::ofstream file(path);
        file << R"JS(
import {world} from 'judas';
export default class {
 constructor({entity}){this.entity=entity;this.state={};}
 start(){
  const w=this.entity.gridWater;
  if(!w?.valid||world.gridWaterRegions.length!==1||w.state.quantity!==16)throw new Error('initial state');
  let rejected=false;try{w.changeVolume({x:0,y:1,z:0},1,1);}catch(_){rejected=true;}
  if(!rejected)throw new Error('mutation outside fixedUpdate');
  rejected=false;try{w.driveWave({x:0,y:.5,z:0},{x:1,y:0,z:0},1,0,1/60,.5);}catch(_){rejected=true;}
  if(!rejected)throw new Error('wave drive outside fixedUpdate');
  const detached=w.state;detached.quantity=0;
  if(w.state.quantity!==16)throw new Error('state aliases native');
  this.state.start=true;
 }
 fixedUpdate(){
  const w=this.entity.gridWater,s=w.state;
  const added=w.changeVolume({x:0,y:1.8,z:0},.125,.8);
  const removed=w.changeVolume({x:0,y:.5,z:0},-.05,.8);
  if(added!==.125||removed!==-.05||Math.abs(w.state.quantity-s.quantity-.075)>1e-10)throw new Error('source receipts');
  for(const [point,amount,radius] of [[{x:NaN,y:0,z:0},1,1],[{x:0,y:0,z:0},Infinity,1],[{x:0,y:0,z:0},1,0]]){
   let rejected=false;try{w.changeVolume(point,amount,radius);}catch(_){rejected=true;}
   if(!rejected)throw new Error('invalid source accepted');
  }
  if(w.state.seaLevel!==null || w.state.seaLevelMaximum!==null || w.state.seaLevelControlled || w.setSeaLevel(1)!==false)throw new Error('inland sea control');
  if(!w.impulse({x:0,y:.5,z:0},{x:1,y:0,z:0},.5))throw new Error('impulse');
  if(!w.driveWave({x:0,y:.5,z:0},{x:100,y:0,z:0},1,.25,1/60,.5))throw new Error('wave drive');
  for(const args of [[0,0,1/60],[1,NaN,1/60],[1,0,0],[1,0,.6]]){
   let rejected=false;try{w.driveWave({x:0,y:.5,z:0},{x:1,y:0,z:0},...args,.5);}catch(_){rejected=true;}
   if(!rejected)throw new Error('invalid wave drive accepted');
  }
  for(const force of [null, {}, {x:NaN,y:0,z:0}, {x:Infinity,y:0,z:0}, {x:"10",y:0,z:0}]){
   let rejected=false;try{w.driveWave({x:0,y:.5,z:0},force,1,0,1/60,.5);}catch(_){rejected=true;}
   if(!rejected)throw new Error('invalid peak force accepted');
  }
  this.state.fixed=true;
 }
})JS";
    }
    AssetDatabase assets;
    assets.Scan(root.string(), (root / "Assets").string());
    AssetRecord record;
    std::string error;
    check(assets.Track(path.string(), record, error), "track ordinary script: " + error);
    ResourceManager resources(nullptr, &assets);
    Scene scene;
    auto &owner = scene.CreateObject("Scripted water");
    owner.fluidVolume = SceneFluidVolumeComponent{};
    auto &f = *owner.fluidVolume;

    f.spacing = .5f;
    f.countX = f.countY = f.countZ = 8;
    f.fillHeight = 1;
    owner.scripts.push_back({1, record.id, true, "{}"});
    ProjectSettings settings;

    settings.advancedFluidDynamics = true;
    RuntimeWorld world;
    world.ConfigureProject(settings);
    const bool built=world.Build(scene, &resources, error);
    check(built, "build water script host: " + error);
    InputSystem input;
    world.UpdateScripts(&input, .016f);
    world.FixedScripts(&input, .016f);
    if (world.Scripts())
        for (const auto &d : world.Scripts()->Diagnostics())
            std::cerr << d.message << '\n';
    check(world.Scripts() && world.Scripts()->Diagnostics().empty(),
          "local Water binding executes without script faults");
    auto state = world.Scripts() ? world.Scripts()->Capture() : std::vector<ScriptStateRecord>{};
    check(state.size() == 1 && state[0].json.find("\"start\":true") != std::string::npos &&
              state[0].json.find("\"fixed\":true") != std::string::npos,
          "readback, execution-phase restrictions and real receipts passed "
          "inside JudasJS");
    check(world.GridWater() &&
              std::abs(world.GridWater()->Find(owner.id)->Quantity() - 16.075) < 1e-9,
          "native arrays agree with script ledger");
    world.Destroy();
    resources.Shutdown();
    failures += WaveProof("local", root / "physical-wave");
    failures += CoastalProof("local", root / "physical-coast");
    fs::remove_all(root);
    std::cout << checks << " checks, " << failures << " failures\n";
    return failures ? 1 : 0;
}
