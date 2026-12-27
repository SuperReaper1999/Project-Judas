#include "../third_party/nlohmann/json.hpp"
#include "Project.h"
#include "RuntimeWorld.h"
#include "SaveArchive.h"
#include "SaveStorage.h"
#include "SceneFingerprint.h"
#include "SceneSerialization.h"
#include "Simulation.h"
#include "WorldPersistence.h"
#include "fluid/GameWaterRuntime.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>

namespace {
int checks = 0, failures = 0;
void Check(bool ok, const std::string &message) {
    ++checks;
    if (!ok) {
        ++failures;
        std::cerr << "FAIL " << message << '\n';
    }
}
Scene Pool() {
    Scene scene;
    scene.Settings().name = "Ordinary project grid-water proof";
    auto &gravity = scene.CreateObject("Gravity");
    gravity.gravity = SceneGravityComponent{};
    gravity.gravity->kind = SceneGravityKind::Uniform;
    gravity.gravity->regionRadius = 10000;
    auto box = [&](const char *name, glm::vec3 at, glm::vec3 half) {
        auto &object = scene.CreateObject(name);
        object.transform.position = at;
        object.body = SceneBodyComponent{};
        object.body->halfExtents = half;
        return object.id;
    };
    box("Floor", {0, -.2f, 0}, {4, .2f, 2.8f});
    box("West", {-4.2f, 1.5f, 0}, {.2f, 1.5f, 3.2f});
    box("East", {4.2f, 1.5f, 0}, {.2f, 1.5f, 3.2f});
    box("South", {0, 1.5f, -3}, {4, 1.5f, .2f});
    box("North", {0, 1.5f, 3}, {4, 1.5f, .2f});
    auto light = box("Float", {-1, 2.3f, 0}, glm::vec3(.35f));
    scene.Find(light)->body->motion = SceneBodyMotion::Dynamic;
    scene.Find(light)->body->mass = 500 * 8 * .35f * .35f * .35f;
    auto dense = box("Sink", {1, 3, 0}, glm::vec3(.3f));
    scene.Find(dense)->body->motion = SceneBodyMotion::Dynamic;
    scene.Find(dense)->body->shape = SceneShape::Sphere;
    scene.Find(dense)->body->radius = .3f;
    scene.Find(dense)->body->mass = 2000 * 4 * 3.14159265f * .3f * .3f * .3f / 3;
    auto &swimmer = scene.CreateObject("Swimmer");
    swimmer.characterMotor = CharacterMotorSettings{};
    swimmer.characterMotor->gravityScale = 0;
    swimmer.transform.position = {0, 1, 0};
    auto &water = scene.CreateObject("Water");
    water.fluidVolume = SceneFluidVolumeComponent{};
    auto &f = *water.fluidVolume;

    f.spacing = .4f;
    f.countX = 20;
    f.countY = 10;
    f.countZ = 14;
    f.fillHeight = 2;
    return scene;
}
EntityId Named(const Scene &scene, const std::string &name) {
    for (const auto &o : scene.Objects())
        if (o.name == name)
            return o.id;
    return 0;
}
double Quantity(const JudasWater::Grid &grid) {
    double v = 0;
    for (const auto &c : grid.Cells())
        v += c.water + c.displaced;
    return v;
}
} // namespace
int main(int argc, char **argv) {
    auto scene = Pool();
    // Separate write/read invocations exercise real process-cold persistence.
    const std::string operation = argc > 1 ? argv[1] : "";
    const std::string directory = argc > 2 ? argv[2] : "";
    const auto waterId = Named(scene, "Water");
    std::string error, text;
    Check(SaveSceneToString(scene, text),
          "grid component writes through normal scene serialization");
    Scene parsed;
    Check(LoadSceneFromString(text, parsed, error) && ScenesEqual(scene, parsed),
          "grid fields roundtrip: " + error);
    RuntimeWorld off;
    ProjectSettings disabled;

    off.ConfigureProject(disabled);
    Check(off.Build(parsed, nullptr, error) && !off.GridWater(),
          "default policy never allocates an advanced backend: " + error);
    auto invalid = parsed;
    auto &invalidGrid = *invalid.Find(waterId)->fluidVolume;
    invalidGrid.countX = invalidGrid.countY = invalidGrid.countZ = std::numeric_limits<int>::max();
    std::string fingerprint;
    Check(!ComputeSceneFingerprint(invalid, fingerprint, error),
          "programmatic extreme dimensions reject before signed multiplication");
    auto longGrid = parsed;
    auto &longComponent = *longGrid.Find(waterId)->fluidVolume;
    longComponent.countX = 1024;
    longComponent.countY = longComponent.countZ = 2;
    longComponent.fillHeight = .4f;
    std::string longText;
    Scene longRead;
    Check(SaveSceneToString(longGrid, longText) && LoadSceneFromString(longText, longRead, error),
          "scene dimensions match the native total-cell contract instead of inheriting the "
          "particle lattice limit");
    ProjectSettings enabled = disabled;
    enabled.advancedFluidDynamics = true;
    {
        Scene tanks;
        auto &gravity=tanks.CreateObject("Gravity");
        gravity.gravity=SceneGravityComponent{};
        gravity.gravity->kind=SceneGravityKind::Uniform;
        gravity.gravity->regionRadius=10000;
        auto tank=[&](float x,float fill){
            auto& object=tanks.CreateObject(x>0?"Right":"Left");
            object.transform.position={x,0,0};
            auto& g=object.fluidVolume.emplace();
            g.countX=g.countY=g.countZ=4;
            g.spacing=1;g.fillHeight=fill;g.finiteLink=true;
            return object.id;
        };
        auto right=tank(2,1),left=tank(-2,3);
        Scene roundtrip;
        std::string data;
        Check(SaveSceneToString(tanks,data) && LoadSceneFromString(data,roundtrip,error) &&
              ScenesEqual(tanks,roundtrip),"finite link survives scene roundtrip");
        RuntimeWorld pair;
        pair.ConfigureProject(enabled);
        if(!pair.Build(roundtrip,nullptr,error)){
            Check(false,"build linked domains: "+error);return 1;
        }
        auto& water=*pair.GridWater();
        water.SetSimulationSuspended(left,true);
        pair.UpdateGridWater(1.f/60);
        Check(water.Find(left)->NetTransfer()<0 &&
              water.Find(left)->NetTransfer()==-water.Find(right)->NetTransfer(),
              "both owners advance irrespective of ID order and idle request");
        auto reject=[&](){
            RuntimeWorld invalidPair;
            invalidPair.ConfigureProject(enabled);
            Check(!invalidPair.Build(tanks,nullptr,error),"reject incomplete or incompatible link");
        };
        auto& other=*tanks.Find(right)->fluidVolume;
        other.finiteLink=false;reject();
        other.finiteLink=true;other.density+=1;reject();
        other.density-=1;tanks.Find(right)->transform.position.x+=1;reject();
        other.finiteLink=false;tanks.Find(left)->fluidVolume->finiteLink=false;
        RuntimeWorld independent;
        independent.ConfigureProject(enabled);
        Check(independent.Build(tanks,nullptr,error),"unlinked domains remain independent");
        tanks.Find(right)->transform.position.x=2;
        other.finiteFaces=2;
        tanks.Find(left)->fluidVolume->finiteFaces=1|4;
        reject(); // no +Z peer
        auto branch=tank(-2,1);
        tanks.Find(branch)->transform.position.z=4;
        auto& spur=*tanks.Find(branch)->fluidVolume;
        spur.finiteLink=false;
        spur.finiteFaces=4;
        reject(); // facing the wrong way
        spur.finiteFaces=8;
        Check(SaveSceneToString(tanks,data) && LoadSceneFromString(data,roundtrip,error) &&
              ScenesEqual(tanks,roundtrip),"reciprocal X/Z faces survive scene roundtrip");
        RuntimeWorld network;
        network.ConfigureProject(enabled);
        if(!network.Build(roundtrip,nullptr,error)){
            Check(false,"build network: "+error);return 1;
        }
        auto& service=*network.GridWater();
        service.SetPaused(branch,true);
        network.UpdateGridWater(1.f/60);
        Check(service.Find(branch)->NetTransfer()==0 && service.Find(right)->NetTransfer()>0,
              "paused neighbour isolates only its connection");
        service.SetPaused(branch,false);
        network.UpdateGridWater(1.f/60);
        Check(service.Find(branch)->NetTransfer()>0,"resumed Z neighbour receives water");
    }
    {
        auto shoreline = Pool();
        for (const char *name : {"Float", "Sink", "Swimmer"})
            shoreline.Find(Named(shoreline, name))->transform.position.x = 30;
        auto &f = *shoreline.Find(waterId)->fluidVolume;
        f.seaEdge = 2;
        f.fillOutline = {{0,0},{8,0},{8,5.6f},{0,5.6f}};
        RuntimeWorld coastal; coastal.ConfigureProject(enabled);
        if (!coastal.Build(shoreline, nullptr, error)) {
            Check(false, "build idle coastline: " + error); return 1;
        }
        auto &service = *coastal.GridWater();
        float current=0, maximum=0; bool controlled=false;
        Check(service.SeaLevel(waterId,current,controlled,maximum) && !controlled && current==2 && maximum==4,
              "authored coast begins at its original fixed level");
        Check(service.SetSimulationSuspended(waterId,true), "coast accepts idle request");
        coastal.UpdateGridWater(1.f/60);
        Check(service.SimulationSuspended(waterId), "uncontrolled idle coast keeps old suspension behavior");
        Check(!service.SetSeaLevel(waterId,-1.f) && !service.SetSeaLevel(waterId,5.f) &&
              !service.SetSeaLevel(waterId,std::numeric_limits<float>::quiet_NaN()),
              "invalid reservoir targets reject without changing state");
        Check(service.SetSeaLevel(waterId,0.f) && service.SeaLevel(waterId,current,controlled,maximum) &&
              controlled && current==0 && service.PersistenceVersion()==2,
              "zero is an active controlled target, not a reset");
        Check(service.SetSeaLevel(waterId,3.f), "override authored coast level");
        for(int i=0;i<6;++i)coastal.UpdateGridWater(1.f/60);
        Check(!service.SimulationSuspended(waterId) && service.Find(waterId)->AddedQuantity()>0,
              "controlled idle coast keeps exchanging over multiple steps");
        bool refusedOldVersion=false;
        try { SaveArchive old; service.Persist(old,1); } catch (const std::exception &) { refusedOldVersion=true; }
        Check(refusedOldVersion, "active override cannot be silently written in a version-one participant");
        SaveArchive saved; service.Persist(saved,2);
        auto corrupt=saved.bytes;
        // count, owner, paused, controlled, then little-endian float level.
        if (corrupt.size() >= 18) { corrupt[14]=0; corrupt[15]=0; corrupt[16]=char(0xa0); corrupt[17]=char(0x40); }
        const auto quantity=service.Find(waterId)->Quantity();
        bool rejected=false;
        try { SaveArchive in(corrupt); service.Persist(in,2); } catch (const std::exception &) { rejected=true; }
        Check(rejected && service.SeaLevel(waterId,current,controlled,maximum) && controlled && current==3 &&
                  service.Find(waterId)->Quantity()==quantity,
              "invalid saved target rejects transactionally without changing the live grid");
        Check(service.SetSeaLevel(waterId,std::nullopt), "clear reservoir override");
        coastal.UpdateGridWater(1.f/60); coastal.UpdateGridWater(1.f/60);
        Check(service.SimulationSuspended(waterId) && service.SeaLevel(waterId,current,controlled,maximum) &&
              !controlled && current==2, "clearing restores authored target and idle policy");
    }
    {
        Scene scaled;
        auto &gravity = scaled.CreateObject("Gravity"); gravity.gravity = SceneGravityComponent{};
        gravity.gravity->kind = SceneGravityKind::Uniform; gravity.gravity->regionRadius = 10000;
        auto &owner = scaled.CreateObject("Scaled coast");
        const auto id = owner.id;
        owner.transform.scale = {2,2,2}; owner.fluidVolume = SceneFluidVolumeComponent{};
        auto &f = *owner.fluidVolume;
        f.spacing=.5f; f.countX=f.countY=f.countZ=4; f.fillHeight=.5f; f.seaEdge=2;
        f.fillOutline={{0,0},{2,0},{2,2},{0,2}};
        RuntimeWorld world; world.ConfigureProject(enabled);
        if (!world.Build(scaled,nullptr,error)) { Check(false,"build scaled coast: "+error); return 1; }
        auto &service=*world.GridWater(); float target=0, maximum=0, before=0, after=0; bool controlled=false;
        Check(service.SeaLevel(id,target,controlled,maximum) && target==.5f && maximum==2 && !controlled,
              "coast target and limit use authored local metres under owner scale");
        service.Find(id)->Surface(0,1,before);
        Check(service.SetSeaLevel(id,1.f), "set scaled coastal target");
        for(int i=0;i<60;++i)world.UpdateGridWater(1.f/60);
        service.Find(id)->Surface(0,1,after);
        Check(service.Error().empty() && service.Find(id)->AddedQuantity()>0 && after>before+.05f,
              "scaled local target causes physical boundary inflow and higher world-scale surface");
    }
    {
        auto inactive = Pool();
        for (const char *name : {"Float", "Sink", "Swimmer"})
            inactive.Find(Named(inactive, name))->transform.position.x = 30;
        RuntimeWorld distant;
        distant.ConfigureProject(enabled);
        if (!distant.Build(inactive, nullptr, error)) {
            Check(false, "build distant-water activity fixture: " + error);
            return 1;
        }
        auto &water = *distant.GridWater();
        const auto id = Named(inactive, "Water");
        const auto before = water.Find(id)->Quantity();
        Check(water.SetSimulationSuspended(id, true), "valid water accepts idle suspension");
        for (int tick = 0; tick < 8; ++tick)
            distant.UpdateGridWater(1.f / 60);
        Check(water.SimulationSuspended(id) && water.Stats(id).totalMs == 0 &&
                  water.Find(id)->Quantity() == before,
              "idle water skips the solver and retains exact quantity");
        auto capsule = distant.Physics().CreateQueryCapsule(.3f, .5f, {{0, 1, 0}, {1, 0, 0, 0}});
        Check(capsule.IsValid(), "publish a character query capsule in the pool");
        distant.UpdateGridWater(1.f / 60);
        Check(!water.SimulationSuspended(id) && water.Stats(id).totalMs > 0,
              "a nearby motor overrides a pending idle request before fluid coupling");
        distant.Physics().ResetBody(capsule, {30, 1, 0}, {1, 0, 0, 0});
        distant.UpdateGridWater(1.f / 60);
        Check(water.SimulationSuspended(id), "empty pool sleeps again after the motor leaves");
        Check(water.AddImpulse(id, {0, 1, 0}, {10, 0, 0}, 1), "apply impulse to an idle pool");
        distant.UpdateGridWater(1.f / 60);
        Check(!water.SimulationSuspended(id), "an explicit impulse receives an authoritative water step");
        Check(water.SetSimulationSuspended(id, false), "clear idle request on return");
        distant.UpdateGridWater(1.f / 60);
        Check(!water.SimulationSuspended(id) && water.Stats(id).totalMs > 0,
              "an explicit resume advances a region even before a body enters");
    }
    RuntimeWorld source;
    source.ConfigureProject(enabled);

    if (!source.Build(scene, nullptr, error)) {
        Check(false, "ordinary RuntimeWorld builds grid water: " + error);
        return 1;
    }
    Check(source.GridWater() && source.GridWater()->Owners() == std::vector<std::uint64_t>{waterId},
          "runtime has exactly the scene-owned grid");
    if (operation == "--read") {
        SaveStorage storage(directory);
        GameSnapshot snapshot;
        bool recovered = false;
        const bool readOkay = storage.Read("runtime-water", snapshot, recovered, error);
        Check(readOkay, "read cold-process fixture: " + error);
        if (!readOkay)
            return 1;
        Scene saved;
        Check(WorldPersistence::SceneFrom(snapshot.participants, saved, error), "read saved scene");
        RuntimeWorld cold;
        cold.ConfigureProject(enabled);
        Check(cold.Build(saved, nullptr, error, nullptr, nullptr, true) &&
                  WorldPersistence::Prepare(cold, error) &&
                  WorldPersistence::Restore(cold, snapshot.participants, error),
              "cold-process restoration: " + error);
        const double expected =
            nlohmann::json::parse(snapshot.metadata).at("quantity").get<double>();
        Check(cold.GridWater() &&
                  std::abs(cold.GridWater()->Find(waterId)->Quantity() - expected) < 1e-10,
              "cold process retains changed quantity");

        Check(cold.IsBuilt(), "cold process resumes");
        InputSystem input;
        for (unsigned i = 0; i < 120; ++i) {
            input.BeginFixedStep();
            StepAuthoritativeWorld(cold, input, 1.f / 60);
        }
        Check(cold.GridWater()->Error().empty() &&
                  std::abs(cold.GridWater()->Find(waterId)->Quantity() - expected) < 1e-8,
              "cold process advances the real solver without reseeding");
        std::cout << checks << " checks, " << failures << " failures\n";
        return failures ? 1 : 0;
    }

    Check(source.IsBuilt(), "ordinary authoritative session starts: " + error);
    InputSystem input;
    auto tick = [&](RuntimeWorld &world, unsigned count) {
        for (unsigned i = 0; i < count; ++i) {
            input.BeginFixedStep();
            StepAuthoritativeWorld(world, input, 1.f / 60);
        }
        Check(world.GridWater()->Error().empty(),
              "ordinary simulation has no grid publication error: " + world.GridWater()->Error());
    };
    tick(source, 600);
    Check(source.GridWater()->Stats(waterId).geometryBakes == 1,
          "moving CharacterMotor and rigid props do not trigger static rebakes");
    if (operation == "--write") {
        const auto accepted = source.GridWater()->ChangeWater(waterId, {0, 2.5f, 0}, 1, .2);
        Check(std::abs(accepted - .2) < 1e-9, "cold fixture changes real inventory");
        GameSnapshot snapshot;
        snapshot.project = "grid-runtime";
        snapshot.scene = "pool";
        snapshot.content = SceneFingerprintSha256("grid-runtime-cold-fixture");
        snapshot.metadata =
            nlohmann::json{{"quantity", source.GridWater()->Find(waterId)->Quantity()}}.dump();
        Check(WorldPersistence::Capture(source, snapshot.participants, error),
              "capture cold fixture: " + error);
        std::filesystem::create_directories(directory);
        SaveStorage storage(directory);
        Check(storage.Write("runtime-water", snapshot, error),
              "write cold-process fixture: " + error);
        std::cout << checks << " checks, " << failures << " failures\n";
        return failures ? 1 : 0;
    }
    Check(std::abs(Quantity(*source.GridWater()->Find(waterId)) - 89.6) < 1e-4,
          "normal runtime conserves the authored water quantity");
    Check(source.SampleWater({0, 1, 0}, {0, 1, 0}, .3f, .2f).immersion > .9f &&
              source.SampleWater({0, 5, 0}, {0, 1, 0}, .3f, .2f).immersion == 0,
          "existing swimming query samples actual grid occupancy");
    Check(std::abs(
              source.Physics().GetTransform(source.RuntimeBody(Named(scene, "Float"))).position.y -
              2) < .3f,
          "real MK2 box floats through normal simulation");
    Check(std::abs(
              source.Physics().GetTransform(source.RuntimeBody(Named(scene, "Sink"))).position.y -
              .3f) < .05f,
          "real MK2 sphere sinks to the physical bottom");
    std::map<std::string, SaveChunk> chunks;
    Check(WorldPersistence::Capture(source, chunks, error) && chunks.count("grid-water"),
          "normal save captures its owned grid: " + error);
    Scene saved;
    Check(WorldPersistence::SceneFrom(chunks, saved, error),
          "normal save reconstructs grid authoring: " + error);
    RuntimeWorld restored;
    restored.ConfigureProject(enabled);
    Check(restored.Build(saved, nullptr, error, nullptr, nullptr, true),
          "private cold construction supports grid water: " + error);
    Check(WorldPersistence::Prepare(restored, error) &&
              WorldPersistence::Restore(restored, chunks, error),
          "normal participant restoration succeeds: " + error);
    Check(std::abs(Quantity(*restored.GridWater()->Find(waterId)) -
                   Quantity(*source.GridWater()->Find(waterId))) < 1e-8,
          "restored quantity is preserved before the first resumed step");

    Check(restored.IsBuilt(), "restored session starts");
    tick(restored, 60);
    Check(restored.RequestOrigin({512, 0, 0}, error) && restored.CommitOrigin(),
          "active grid follows normal origin shifts: " + error);
    Check(restored.SampleWater({-512, 1, 0}, {0, 1, 0}, .3f, .2f).immersion > .9f,
          "water query remains anchored after rebasing");
    Check(std::abs(Quantity(*restored.GridWater()->Find(waterId)) - 89.6) < 1e-4,
          "origin shift does not alter quantity");
    // Real scene streaming can replace colliders around a resident water owner.
    SceneObject wall;
    wall.id = 100;
    wall.name = "Streamed wall";
    wall.body = SceneBodyComponent{};
    wall.body->halfExtents = {.2f, 1, .4f};
    wall.transform.position = {-1, 1, 1};
    Check(source.StageRegionObject(wall, wall, error),
          "stage ordinary streamed collider: " + error);
    source.PublishRegion({wall.id});
    tick(source, 1);
    Check(source.GridWater()->Stats(waterId).geometryBakes == 2,
          "published streamed collider invalidates cached capacity");
    source.HideRegion({wall.id});
    source.RemoveRegionObject(wall.id);
    tick(source, 1);
    Check(source.GridWater()->Stats(waterId).geometryBakes == 3 &&
              std::abs(Quantity(*source.GridWater()->Find(waterId)) - 89.6) < 1e-4,
          "unloaded collider invalidates geometry without losing displaced water");
    auto moved = scene.Find(waterId)->transform;
    moved.position.x += 1;
    Check(!source.SetRuntimeTransform(waterId, moved),
          "water owner teleport rejects rather than detaching the grid");
    Check(!source.DestroyEntity(waterId, &error),
          "water owner destruction rejects rather than deleting quantity");
    auto duplicate = scene;
    auto copy = *scene.Find(waterId);
    auto &second = duplicate.CreateObject("Second independent water");
    copy.id = second.id;
    second = copy;
    RuntimeWorld overlapping;
    overlapping.ConfigureProject(enabled);
    Check(!overlapping.Build(duplicate, nullptr, error) &&
              error.find("overlap") != std::string::npos,
          "overlapping independent domains reject before double coupling");
    auto missing = chunks;
    missing.erase("grid-water");
    RuntimeWorld reject;
    reject.ConfigureProject(enabled);
    reject.Build(saved, nullptr, error, nullptr, nullptr, true);
    Check(!WorldPersistence::Restore(reject, missing, error),
          "missing grid participant rejects instead of reseeding initial water");
    // A level construction chart can be a few metres from the pole.
    // Its centre acceleration is then tilted even though local down is
    // a valid pressure reference for every cell.
    for (bool selected : {false,true}) {
        Scene offset=Pool();
        auto& source=offset.Objects().front();
        source.gravity->kind=SceneGravityKind::Radial;
        source.transform.position={3,-512,0};
        if(selected) offset.Find(waterId)->gravitySelection=GravitySelection{GravitySelection::Mode::Field,source.id};
        RuntimeWorld local;
        local.ConfigureProject(enabled);
        const bool built=local.Build(offset,nullptr,error);
        Check(built,"off-axis radial pool: "+error);
        if(built){
            const auto* grid=local.GridWater()->Find(waterId);
            std::map<std::string, SaveChunk> state;
            RuntimeWorld cold;
            cold.ConfigureProject(enabled);
            Scene recovered;
            const bool loaded=WorldPersistence::Capture(local,state,error) &&
                WorldPersistence::SceneFrom(state,recovered,error) &&
                cold.Build(recovered,nullptr,error,nullptr,nullptr,true) &&
                WorldPersistence::Prepare(cold,error) && WorldPersistence::Restore(cold,state,error);
            Check(loaded, "cold radial basin: "+error);
            for(int x : {0,19}){
                const auto p=grid->ToWorld(grid->Center(grid->Index(x,1,5)));
                Check(glm::distance(grid->Gravity(p),glm::normalize(source.transform.position-p)*9.81f)<1.e-5f,
                      "retain actual radial gravity at both banks");
                Check(loaded && glm::distance(cold.GridWater()->Find(waterId)->Gravity(p), grid->Gravity(p))<1.e-5f,
                      "restore lateral gravity before the first resumed step");
            }
        }
    }
    for (bool uniform : {false,true}) {
        Scene bad=Pool();
        auto& source=bad.Objects().front();
        source.gravity->kind=SceneGravityKind::Radial;
        source.transform.position={3,-3,0};
        if(uniform) bad.Find(waterId)->gravitySelection=GravitySelection{GravitySelection::Mode::Uniform,0,{.1f,-9.81f,0}};
        RuntimeWorld unsafe;
        unsafe.ConfigureProject(enabled);
        error.clear();
        Check(!unsafe.Build(bad,nullptr,error) && error.find("gravity")!=std::string::npos,
              "reject excessive curvature and misaligned uniform overrides");
    }
    for (const bool radial : {false, true}) {
        Scene environment = Pool();
        const auto rotation = glm::angleAxis(.6f, glm::normalize(glm::vec3(1, 0, 1)));
        if (radial) {
            environment.Objects().front().gravity->kind = SceneGravityKind::Radial;
            environment.Objects().front().transform.position = {0, -80, 0};
        } else
            for (auto &o : environment.Objects()) {
                o.transform.position = rotation * o.transform.position;
                o.transform.rotation = rotation * o.transform.rotation;
            }
        RuntimeWorld planet;
        planet.ConfigureProject(enabled);
        Check(planet.Build(environment, nullptr, error), "build rotated/radial chart: " + error);

        Check(planet.IsBuilt(), "start gravity comparison");
        std::vector<double> times;
        std::ofstream csv;
        if (!directory.empty())
            csv.open(std::filesystem::path(directory) / (radial ? "radial.csv" : "rotated.csv"));
        if (csv)
            csv << "step,totalMs,solverMs,preparationMs,couplingMs,quantity,stored,"
                   "speed,pressureResidual,geometryBakes,bytes\n";
        for (unsigned i = 0; i < 1800; ++i) {
            if (i == 120)
                planet.GridWater()->AddImpulse(
                    waterId, radial ? glm::vec3(0, 1, 0) : rotation * glm::vec3(0, 1, 0),
                    radial ? glm::vec3(30, 10, 0) : rotation * glm::vec3(30, 10, 0), 1);
            input.BeginFixedStep();
            StepAuthoritativeWorld(planet, input, 1.f / 60);
            const auto stats = planet.GridWater()->Stats(waterId);
            const auto &v = planet.GridWater()->Find(waterId)->Stats();
            if (i >= 60)
                times.push_back(stats.totalMs);
            if (csv)
                csv << i << ',' << stats.totalMs << ',' << v.milliseconds << ','
                    << stats.preparationMs << ',' << stats.couplingMs << ',' << v.water << ','
                    << v.storedDisplacement << ',' << v.maximumSpeed << ',' << v.pressureResidual
                    << ',' << stats.geometryBakes << ',' << stats.bytes << '\n';
            if (!planet.GridWater()->Error().empty())
                break;
        }
        Check(planet.GridWater()->Error().empty() && times.size() == 1740,
              "sustained disturbed gravity chart advances every requested "
              "interval: " +
                  planet.GridWater()->Error());
        Check(std::abs(Quantity(*planet.GridWater()->Find(waterId)) - 89.6) < 1e-4,
              "sustained gravity comparison conserves quantity");
        std::sort(times.begin(), times.end());
        if (!times.empty())
            std::cout << (radial ? "radial" : "rotated") << " runtime median/p95/worst ms "
                      << times[times.size() / 2] << ' '
                      << times[std::size_t(std::ceil(times.size() * .95)) - 1] << ' '
                      << times.back() << '\n';
    }
    std::cout << checks << " checks, " << failures << " failures\n";
    return failures ? 1 : 0;
}
