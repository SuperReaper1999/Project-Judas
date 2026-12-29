// Process helper for test_dedicated_regions.py. Only the real judas_server hosts.
#include "InputSystem.h"
#include "JobSystem.h"
#include "NetworkSession.h"
#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "SceneFingerprint.h"
#include "SceneSerialization.h"
#include "SceneSession.h"
#include "Simulation.h"
#include "WorldStreaming.h"
#include "modding/ModRuntime.h"
#include "scripting/compiled/ModuleHost.h"

#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>

namespace {
void Require(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

// Install a scene through normal immutable package storage. Versions differ
// only in package metadata, so scene hashes alone cannot pass the mismatch test.
void Select(Project& project, const std::string& version) {
    using namespace JudasMods;
    std::string error, root;
    Contract contract;
    contract.enabled = true;
    contract.game = "workshop-stream-test";
    contract.gameVersion = contract.version = "1.0.0";
    contract.registries = RegistryIdentity(project);
    contract.additions = {"scene"};
    if (project.Settings().modContract.empty()) {
        project.Settings().modContract = ToJSON(contract).dump();
        Require(project.Save(error), error);
    }
    Package package;
    auto& m = package.manifest;
    m.game = contract.game;
    m.gameVersion = m.contractVersion = "1.0.0";
    m.id = "yard";
    m.version = version;
    m.name = "Workshop yard";
    m.author = "Judas";
    m.license = "Project license";
    m.notices = {"NOTICE.txt"};
    m.scenes = {"Scenes/yard.judas"};
    std::ifstream scene(project.Resolve("Scenes/depot.judas"), std::ios::binary);
    Require(bool(scene), "missing scene fixture");
    package.files[m.scenes.front()] = std::string(std::istreambuf_iterator<char>(scene), {});
    package.files["NOTICE.txt"] = "Disposable workshop scenery";
    for (const auto& [name, data] : package.files)
        m.files.push_back({name, SceneFingerprintSha256(data), data.size()});
    std::string encoded;
    Require(EncodePackage(package, encoded, error) && DecodePackage(encoded, package, error), error);
    Require(GameModDirectory(contract, root, error), error);
    Store store(root);
    Require(store.Install(contract, package, error), error);
    Require(store.Enable(contract, "yard", version, package.hash, false, error), error);
    Require(PrepareSession(project, false, error) && project.ModSession(), error);
    std::cout << "signature " << project.ModSession()->snapshot.resolution.signature << std::endl;
}

void Observe(Project& project, unsigned port, int expected) {
    std::string error;
    Require(JudasMods::PrepareSession(project, false, error), error);
    AssetDatabase assets;
    if (project.ModSession()) assets = project.ModSession()->assets;
    else assets.Scan(project.RootDir(), project.AssetsDir());
    Scene scene;
    Require(LoadSceneFromFile(project.StartupScenePath(), scene, error), error);
    JobSystem jobs(2);
    ResourceManager resources(nullptr, &assets, &jobs);
    JudasCompiled::ModuleHost::Lease modules;
    Require(JudasCompiled::ModuleHost::Acquire(assets, modules, error), error);
    RuntimeWorld world;
    world.SetSceneControl(std::make_shared<SceneSession>(project, project.StartupScenePath()));
    world.ConfigureProject(project.Settings());
    Require(world.Build(scene, &resources, error, &project.Settings().classification,
                        &project.Settings().navigation), error);
    InputSystem input;
    Require(input.SetMap(project.Settings().input, error), error);
    auto& net = world.Network();
    NetworkSession::Options options;
    options.port = port;
    options.address = "127.0.0.1";
    options.controls = {"interact"};
    Require(!net.Host(options, error), "listen server accepted");
    error.clear();
    Require(net.Join(options, error), error);
    const auto start = std::chrono::steady_clock::now();
    bool ready = false;
    for (;;) {
        double t = std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
        Require(t < 60, "observer timeout");
        resources.Pump();
        world.PumpNetwork(t);
        if (net.Status() == "disconnected") {
            Require(expected ? ready : !net.Stats().snapshots && net.Entries().empty(),
                    "unexpected disconnect or incompatible publication");
            std::cout << "disconnected " << net.Error() << std::endl;
            return;
        }
        input.BeginFixedStep();
        StepAuthoritativeWorld(world, input, 1.f/60);
        world.SceneControl()->AdvanceStreaming(world, false);
        Require(!world.SceneControl()->StreamingIfLoaded()->Stats().active, "client activated server region");
        if (!ready && net.Stats().snapshots >= 3) {
            const auto entries = net.Entries();
            EntityPhysicalState pose;
            Require(expected && entries.size()==1 && entries.front().entity==30 &&
                    entries.front().owner=="host" && world.GetEntityState(30, pose) &&
                    pose.position.x==expected &&
                    JudasMods::JSON::parse(entries.front().state).at("count")==expected,
                    "unexpected authoritative root");
            ready = true;
            std::cout << "observed " << expected << " entry " << entries.front().id << std::endl;
            if (expected == 7) Require(net.SendInput({{"interact",1.f}}, error), error);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}
}

int main(int argc, char** argv) try {
    Require(argc==4 || argc==5, "select PROJECT VERSION | observe PROJECT PORT EXPECTED");
    Project project;
    std::string error;
    Require(project.Load(argv[2], error), error);
    if (argc==4 && std::string(argv[1])=="select") Select(project, argv[3]);
    else if (argc==5 && std::string(argv[1])=="observe")
        Observe(project, std::stoul(argv[3]), std::stoi(argv[4]));
    else throw std::runtime_error("invalid mode");
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << std::endl;
    return 1;
}
