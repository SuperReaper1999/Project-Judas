#include "InteractivePlay.h"
#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "SaveService.h"
#include "SceneSerialization.h"
#include "SceneSession.h"
#include "WorldPersistence.h"
#include "WorldStreaming.h"
#include "fluid/GameWaterRuntime.h"
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
using namespace std::chrono_literals;
namespace fs = std::filesystem;

void Require(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

template<class Step> void Wait(Step step, const std::string& label) {
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    do {
        if (step()) return;
        std::this_thread::sleep_for(1ms);
    } while (std::chrono::steady_clock::now() < deadline);
    throw std::runtime_error("timeout: " + label);
}

void AwaitRegion(WorldStreaming& stream, const std::string& state) {
    Wait([&] {
        stream.Advance(false);
        const auto row = stream.Regions().at(0);
        Require(row.state != "failed", row.error);
        return row.state == state;
    }, "region " + state);
}

void CheckDormantRecords(const Project& project, const Scene& root, SceneObjectId owner,
                        const WorldManifest& manifest, ResourceManager& resources) {
    std::string error;
    Project dormantProject = project;
    // A solver-disabled project can still adopt and suspend dormant authoring.
    // Use its real archive records to exercise the two historical ownership
    // shapes without hard-coding offsets or changing the slot format.
    dormantProject.Settings().advancedFluidDynamics = false;
    RuntimeWorld dormant;
    dormant.ConfigureProject(dormantProject.Settings());
    Require(dormant.Build(root, &resources, error) && !dormant.GridWater(), error);
    WorldStreaming metadata(dormant, resources, dormantProject, manifest);
    const auto lease = metadata.Request("shore", false, error);
    Require(lease != 0, error);
    AwaitRegion(metadata, "active");
    const auto key = metadata.PersistentKey(owner);
    Require(metadata.Adopt(owner, "shore", error), error);
    auto rejectInEnabledProject = [&] {
        const auto version = metadata.ArchiveVersion();
        SaveArchive saved;
        metadata.Persist(saved, version);
        std::map<std::string, SaveChunk> chunks;
        Scene live;
        Require(WorldPersistence::Capture(dormant, chunks, error), error);
        Require(WorldPersistence::SceneFrom(chunks, live, error), error);
        RuntimeWorld candidate;
        candidate.ConfigureProject(project.Settings());
        Require(candidate.Build(live, &resources, error, nullptr, nullptr, true), error);
        WorldStreaming staging(candidate, resources, project, manifest);
        SaveArchive input(saved.bytes);
        try {
            staging.Persist(input, version);
        } catch (const std::runtime_error& failure) {
            Require(std::string(failure.what()).find("Grid Water") != std::string::npos,
                    failure.what());
            return;
        }
        throw std::runtime_error("enabled project accepted saved regional Grid Water ownership");
    };
    rejectInEnabledProject();
    Require(metadata.Release(lease), "release dormant owner");
    AwaitRegion(metadata, "unloaded");
    rejectInEnabledProject();
    Require(metadata.Request("shore", false, error) != 0, error);
    AwaitRegion(metadata, "active");
    const auto revisited = metadata.ResolvePersistentKey(key);
    Require(revisited && metadata.Owner(revisited) == "shore" &&
            dormant.RuntimeDefinition(revisited)->fluidVolume && !dormant.GridWater(),
            "dormant authoring lost on revisit");
    std::cout << "PASS dormant adoption and revisit; invalid active and suspended archives rejected\n";
}

void CheckPreflight(const Project& project, const AssetDatabase& assets, WorldRegion region) {
    Scene mixed;
    for (unsigned i = 0; i < 6; ++i) {
        auto& grid = mixed.CreateObject("Pool").fluidVolume.emplace();
        grid.countX = 4;
        grid.countY = 3;
        grid.countZ = 2;
        grid.spacing = 1;
        if (i == 1) grid.finiteLink = true;
        if (i == 2) grid.finiteFaces = 1;
        if (i == 3) {
            grid.seaEdge = 0;
            grid.fillOutline = {{0,0}, {4,0}, {4,2}, {0,2}};
        }
    }
    std::string error;
    region.scene = "Scenes/mixed.judas";
    region.policy = "resident";
    Require(SaveSceneToFile(mixed, project.Resolve(region.scene), error), error);
    PreparedWorldRegion prepared;
    prepared.fingerprint = "untouched";
    Require(!PrepareWorldRegion(region, project, assets, prepared, error),
            "resident policy bypassed root ownership");
    for (const auto* detail : {"region shore", "resident policy", "Scenes/mixed.judas",
                               "6 grid(s), 144 authored cells, 2 linked, 1 sea",
                               "[local 1 4x3x2]", "[local 2 4x3x2 linked]",
                               "[local 3 4x3x2 linked]", "[local 4 4x3x2 sea]", "+2 more"})
        Require(error.find(detail) != std::string::npos, "missing ownership detail: " + error);
    Require(error.find("[local 5 ") == std::string::npos && prepared.fingerprint == "untouched",
            "unbounded report or partial publication");
    std::cout << "PASS bounded Grid Water preflight: " << error << '\n';
}

void CheckOwnership(const fs::path& dir) {
    std::string error;
    Project project;
    Require(Project::CreateNew(dir.string(), "Water ownership", project, error), error);
    Scene root, shore;
    const auto owner = root.CreateObject("Basin").id;
    auto& grid = root.Find(owner)->fluidVolume.emplace();
    grid.countX = grid.countY = grid.countZ = 4;
    grid.spacing = grid.fillHeight = 1;
    const auto marker = shore.CreateObject("Removable marker").id;
    const auto survivor = shore.CreateObject("Resident marker").id;
    project.Settings().advancedFluidDynamics = true;
    project.Settings().startupScene = "Scenes/root.judas";
    Require(SaveSceneToFile(root, project.StartupScenePath(), error), error);
    Require(SaveSceneToFile(shore, project.Resolve("Scenes/shore.judas"), error), error);
    const auto manifestPath = project.Resolve("Assets/map.judasworld");
    std::ofstream(manifestPath) << "JudasWorld 1\nregion \"shore\" \"Scenes/shore.judas\" "
        "0 0 0 0 0 0 1 4 4 4 0 \"snapshot\" 65536 \"\"\n";
    AssetDatabase assets;
    assets.Scan(project.RootDir(), project.AssetsDir());
    AssetRecord asset;
    Require(assets.Track(manifestPath, asset, error), error);
    project.Settings().worldManifest = asset.id;
    Require(project.Save(error), error);
    JobSystem jobs(2);
    ResourceManager resources(nullptr, &assets, &jobs);
    auto session = std::make_shared<SceneSession>(project, project.StartupScenePath());
    auto world = std::make_unique<RuntimeWorld>();
    world->ConfigureProject(project.Settings());
    world->SetSceneControl(session);
    Require(world->Build(root, &resources, error), error);
    auto* stream = session->Streaming(*world, error);
    Require(stream != nullptr, error);
    const auto request = stream->Request("shore", false, error);
    Require(request != 0, error);
    AwaitRegion(*stream, "active");
    auto* water = world->GridWater();
    Require(water && water->Find(owner), "missing root grid");
    const auto authored = water->Find(owner)->Quantity();
    const auto accepted = water->ChangeWater(owner, {0, 1, 0}, 1, .25);
    Require(std::abs(accepted - .25) < 1e-9 && water->SetPaused(owner, true), "edit root grid");
    const auto expected = authored + accepted;
    const auto key = stream->PersistentKey(owner);
    Require(!stream->Adopt(owner, "shore", error), "active region accepted a root Grid Water owner");
    Require(error.find("root") != std::string::npos && error.find("Grid Water") != std::string::npos &&
            error.find("entity " + std::to_string(owner) + " into region shore") != std::string::npos,
            "adoption did not identify the root Grid Water restriction: " + error);
    Require(stream->Owner(owner) == "root" && stream->ResolvePersistentKey(key) == owner,
            "failed adoption changed ownership or identity");
    Require(world->DestroyEntity(stream->Resolve("shore", marker), &error), error);
    Require(stream->Release(request), "release shore");
    AwaitRegion(*stream, "unloaded");
    Require(water->Paused(owner) && std::abs(water->Find(owner)->Quantity() - expected) < 1e-9,
            "unloading shore changed root water");

    InteractivePlay play;
    auto* saves = session->Saves(resources);
    auto slot = [&](const std::string& operation) {
        const auto id = saves->Request(operation, "ownership", "", "{}", error);
        Require(id != 0, error);
        Wait([&] {
            resources.Pump();
            saves->Advance(world, play, error);
            const auto* status = saves->Status(id);
            Require(status && status->state != "failed", status ? status->error : "missing request");
            return status->state == "completed";
        }, operation);
    };
    slot("save");
    Require(water->SetPaused(owner, false), "unpause before reload");
    slot("load");
    stream = session->Streaming(*world, error);
    Require(stream && stream->Regions().front().state == "unloaded", "cold region residency");
    water = world->GridWater();
    Require(water && water->Owners() == std::vector<EntityId>{owner} && water->Paused(owner) &&
            std::abs(water->Find(owner)->Quantity() - expected) < 1e-9, "cold grid state");
    Require(stream->Request("shore", false, error) != 0, error);
    AwaitRegion(*stream, "active");
    Require(stream->Resolve("shore", marker) == 0 && stream->Resolve("shore", survivor) != 0,
            "regional tombstone or surviving marker changed");
    Require(stream->Owner(owner) == "root" && stream->ResolvePersistentKey(key) == owner,
            "shore revisit changed root identity");
    slot("delete");
    play.End();
    std::cout << "PASS root ownership, region removal, slot restore and revisit; water="
              << authored << " -> " << expected << '\n';

    WorldManifest manifest;
    Require(LoadWorldManifest(manifestPath, manifest, error), error);
    auto imported = manifest.regions.at("shore");
    imported.scene = project.Settings().startupScene;
    PreparedWorldRegion prepared;
    Require(!PrepareWorldRegion(imported, project, assets, prepared, error) &&
            error.find("Grid Water") != std::string::npos, "import accepted a root-only grid");
    CheckPreflight(project, assets, imported);
    CheckDormantRecords(project, root, owner, manifest, resources);
}
} // namespace

int main() {
    try {
        const auto dir = fs::temp_directory_path() / ("judas-region-water-" +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
#if defined(__linux__) && !defined(__ANDROID__)
        Require(setenv("XDG_DATA_HOME", (dir / "profile").c_str(), 1) == 0, "isolate save profile");
#endif
        CheckOwnership(dir);
        fs::remove_all(dir);
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL " << e.what() << '\n';
        return 1;
    }
}
