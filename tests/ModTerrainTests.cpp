#include "InteractivePlay.h"
#include "PlanetTerrain.h"
#include "Prefab.h"
#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "SaveService.h"
#include "SceneFingerprint.h"
#include "SceneSerialization.h"
#include "SceneSession.h"
#include "WorldStreaming.h"
#include "authoring/ModAuthoring.h"
#include "terrain/TerrainAsset.h"
#include "terrain/TerrainBrush.h"
#include "terrain/TerrainPreparation.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
namespace fs = std::filesystem;
using namespace JudasMods;
using Clock = std::chrono::steady_clock;

void Check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

std::string Read(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    Check(bool(file), "read " + path.string());
    return {std::istreambuf_iterator<char>(file), {}};
}

void Write(const fs::path& path, const std::string& bytes) {
    std::ofstream file(path, std::ios::binary);
    Check(bool(file.write(bytes.data(), bytes.size())), "write " + path.string());
}

std::string Encode(const TerrainV2::Source& source) {
    std::vector<uint8_t> bytes;
    std::string error;
    Check(TerrainV2::EncodeAsset(source, bytes, error), error);
    return {bytes.begin(), bytes.end()};
}

void ReplacePayload(Package& package, const std::string& path, const std::string& bytes) {
    package.files.at(path) = bytes;
    for (auto& file : package.manifest.files) if (file.path == path) {
        file.size = bytes.size();
        file.hash = SceneFingerprintSha256(bytes);
        return;
    }
    throw std::runtime_error("fixture inventory missing " + path);
}

void RejectInstall(const Project& game, Package package, const std::string& reason) {
    std::string bytes, error;
    Check(EncodePackage(package, bytes, error) && DecodePackage(bytes, package, error), error);
    Check(!InstallForGame(game, package, error) && error.find(reason) != std::string::npos,
          "expected " + reason + ", got " + error);
    std::cout << "Rejected installation: " << error << '\n';
}

std::string Slot(const std::string& op, SceneSession& session, ResourceManager& resources,
                 std::unique_ptr<RuntimeWorld>& world, InteractivePlay& play) {
    std::string error;
    auto* saves = session.Saves(resources);
    const auto id = saves->Request(op, "ridge", "", "{}", error);
    Check(id != 0, error);
    const auto deadline = Clock::now() + std::chrono::seconds(20);
    do {
        resources.Pump();
        saves->Advance(world, play, error);
        const auto* status = saves->Status(id);
        Check(status != nullptr, "missing save request");
        if (status->state == "failed") return status->error;
        if (status->state == "completed") return {};
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } while (Clock::now() < deadline);
    throw std::runtime_error("timed out during " + op);
}

void PlayTerrain(Project& game, const Package& package, Store& store, const std::string& scenePath,
                 EntityId owner, const AssetId& asset) {
    std::string error;
    Check(PrepareSession(game, false, error) && game.ModSession(), error);
    const auto& assets = game.ModSession()->assets;
    const auto* record = assets.Find(asset);
    Check(record && record->owner == package.manifest.id && record->readOnly &&
          record->type == AssetType::Terrain, "effective terrain record lost ownership");
    const auto logical = "Mods/" + package.manifest.id + "/" + scenePath;
    const auto path = game.Resolve(logical);
    Scene scene;
    Check(LoadSceneFromFile(path, scene, error), error);
    JobSystem jobs(2);
    ResourceManager resources(nullptr, &assets, &jobs);
    auto session = std::make_shared<SceneSession>(game, path);
    Check(session->Current() == logical, "mod scene identity");
    auto world = std::make_unique<RuntimeWorld>();
    world->ConfigureProject(game.Settings());
    world->SetSceneControl(session);
    Check(world->Build(scene, &resources, error), error);
    auto height = [&] {
        auto hit = world->Physics().Raycast({0, 12, 0}, {0, -1, 0}, 24);
        Check(hit.hit && world->EntityIdOfBody(hit.body) == owner, "missing landscape collision");
        return hit.point.y;
    };
    TerrainV2::SurfaceBrush brush;
    brush.radius = 4;
    brush.strength = 1;
    auto sculpt = [&] {
        Check(world->LiveTerrain().Surface(owner, {0, height(), 0}, brush, error), error);
        Check(world->LiveTerrain().Wait(owner, error), error);
    };
    Check(std::abs(height() - 3) < .001f, "installed source height");
    sculpt();
    Check(std::abs(height() - 4) < .001f, "raised terrain collision");
    InteractivePlay play;
    error = Slot("save", *session, resources, world, play);
    Check(error.empty(), error);
    sculpt();
    Check(std::abs(height() - 5) < .001f, "second terrain edit");
    error = Slot("load", *session, resources, world, play);
    Check(error.empty(), error);
    Check(std::abs(height() - 4) < .001f && world->RuntimeDefinition(owner)->landscape->asset == asset,
          "slot lost edited height or qualified identity");
    Check(Read(record->path) == package.files.at(package.manifest.assets.front().path),
          "runtime modified installed terrain bytes");
    Check(store.Disable(package.manifest.id, error), error);
    Check(!store.Remove(package.manifest.id, package.manifest.version, package.hash, error),
          "removed a leased version");
    Check(std::abs(height() - 4) < .001f, "disabled loadout changed the running session");
    play.End();
    std::cout << "Collision metres: authored 3, edited 4, edited again 5, restored 4. "
                 "Disabled session retained its terrain lease.\n";
}

void CheckDependent(const Project& game, const Contract& contract, Store& store,
                    const fs::path& root, const std::string& archive, const Package& provider,
                    const Scene& prefab, const AssetId& anchor, const AssetId& terrain) {
    std::string error;
    Project mod;
    Check(NewModProject((root/"kit").string(), (root/"trail").string(), "trail", mod, error), error);
    Check(BindDependency(mod, archive, error), error);
    Manifest draft;
    const auto path = mod.Resolve("mod.json");
    Check(ParseManifest(Read(path), draft, error, true), error);
    const auto& ridge = provider.manifest;
    draft.dependencies = {{ridge.id, ridge.version}};
    draft.imports = {{"base","anchor",{"prefab",anchor}}, {ridge.id,"ridge",{"terrain",terrain}}};
    Write(path, ToJSON(draft).dump());
    Scene instance;
    SceneObjectId id;
    Check(InstantiatePrefab(instance, prefab, anchor, {}, id, error), error);
    instance.Find(id)->prefabOverrides["terrain.asset"] = "\"" + terrain + "\"";
    Check(SaveSceneToFile(instance, mod.StartupScenePath(), error), error);
    Package trail;
    Check(AuthorPackage(mod, draft, trail, error), error);
    auto undeclared = trail;
    undeclared.manifest.imports.pop_back();
    RejectInstall(game, undeclared, "undeclared terrain prefab override");
    Check(InstallForGame(game, trail, error), error);
    Check(store.Enable(contract, draft.id, draft.version, trail.hash, false, error), error);
    {
        Project view = game;
        Check(PrepareSession(view, false, error) && view.ModSession(), error);
        const auto& assets = view.ModSession()->assets;
        WorldRegion region;
        region.id = "trailhead";
        region.scene = "Mods/" + draft.id + "/" + mod.MakeRelative(mod.StartupScenePath());
        PreparedWorldRegion prepared;
        Check(PrepareWorldRegion(region, view, assets, prepared, error), error);
        const auto* object = prepared.source.Find(id);
        const auto* record = assets.Find(terrain);
        Check(object && object->landscape && object->landscape->asset == terrain &&
              record && record->owner == ridge.id, "dependent terrain import changed identity");
        TerrainV2::AssetPages pages;
        Check(pages.Open(record->path, error), error);
        const auto& product = prepared.terrains.at(id);
        Check(product && product->asset == terrain && product->fingerprint == pages.Index().fingerprint &&
              !product->geometry.chunks.empty(), "region preparation lost its native terrain source");
    }
    Check(store.Disable(draft.id, error) && store.Remove(draft.id, draft.version, trail.hash, error), error);
    std::cout << "Prepared a dependent mod region with the exported terrain ID and native source fingerprint.\n";
}

void Run(const fs::path& root, const std::string& unique, const std::string& docs) {
    std::string error;
    Project game, mod;
    Check(Project::CreateNew((root/"game").string(), "Terrain " + unique, game, error), error);
    Scene baseScene;
    baseScene.CreateObject("Base marker");
    game.Settings().startupScene = "Scenes/base.judas";
    Check(SaveSceneToFile(baseScene, game.StartupScenePath(), error), error);
    AssetDatabase base;
    base.Scan(game.RootDir(), game.AssetsDir());
    auto track = [&](const fs::path& path) {
        AssetRecord record;
        Check(base.Track(path.string(), record, error), error);
        return record.id;
    };
    TerrainV2::Source source = TerrainV2::Create(33, 33, 1);
    std::fill(source.heights.begin(), source.heights.end(), 3.f);
    const auto privatePath = game.Resolve("Assets/private.judasterrain");
    Write(privatePath, Encode(source));
    const auto privateTerrain = track(privatePath);
    Scene prefab;
    prefab.CreateObject("Landscape anchor").body.emplace();
    const auto prefabPath = game.Resolve("Assets/anchor.judasprefab");
    Check(SaveSceneToFile(prefab, prefabPath, error), error);
    const auto anchor = track(prefabPath);
    // An uncompressed 1x1, 24-bit TGA is a real imported base texture.
    std::string pixel(21, '\0');
    pixel[2] = 2;
    pixel[12] = pixel[14] = 1;
    pixel[16] = 24;
    pixel[19] = 96;
    const auto texturePath = game.Resolve("Assets/grass.tga");
    Write(texturePath, pixel);
    const auto grass = track(texturePath);

    Contract contract;
    contract.enabled = true;
    contract.game = "terrain-" + unique;
    contract.version = contract.gameVersion = "1.0.0";
    contract.registries = RegistryIdentity(game);
    contract.additions = {"terrain", "scene"};
    contract.published["grass"] = {"texture", grass};
    contract.published["anchor"] = {"prefab", anchor};
    game.Settings().modContract = ToJSON(contract).dump();
    Check(game.Save(error), error);
    const auto kit = (root/"kit").string();
    Check(ExportKit(game, kit, docs, error), error);
    Check(NewModProject(kit, (root/"mod").string(), "ridge", mod, error), error);
    Manifest draft;
    const auto draftPath = mod.Resolve("mod.json");
    Check(ParseManifest(Read(draftPath), draft, error, true), error);
    draft.imports = {{"base","grass",{"texture",grass}}, {"base","anchor",{"prefab",anchor}}};
    Write(draftPath, ToJSON(draft).dump());
    AssetDatabase authorAssets;
    Check(OpenAuthorAssets(mod, authorAssets, error), error);
    const std::string terrainPath = "Assets/ridge.judasterrain";
    source.layerTextures[0] = grass;
    Write(mod.Resolve(terrainPath), Encode(source));
    AssetRecord terrain;
    Check(authorAssets.Track(mod.Resolve(terrainPath), terrain, error), error);
    draft.exports["ridge"] = {"terrain", terrain.id};
    Write(draftPath, ToJSON(draft).dump());
    Scene scene;
    auto& owner = scene.CreateObject("Mod landscape");
    owner.body.emplace();
    owner.landscape = SceneLandscapeSettings{terrain.id};
    const auto scenePath = mod.MakeRelative(mod.StartupScenePath());
    Check(SaveSceneToFile(scene, mod.StartupScenePath(), error), error);
    Package package;
    Check(AuthorPackage(mod, draft, package, error), error);
    const auto archive = (root/"ridge.judasmod").string();
    Check(WritePackage(archive, package, error) && ReadPackage(archive, package, error), error);
    const auto& inventory = package.manifest.assets;
    Check(inventory.size() == 1 && inventory.front().id == terrain.id &&
          terrain.id == QualifiedAsset(contract.game, draft.id, inventory.front().local),
          "author ledger/inventory did not bind the terrain to its owner");

    auto forged = package;
    forged.manifest.assets.front().id = privateTerrain;
    std::string encoded;
    Check(!EncodePackage(forged, encoded, error) && error.find("owner-qualified") != std::string::npos,
          "foreign terrain ID passed inventory validation: " + error);
    auto replacement = contract;
    replacement.replacements["ridge"] = {{"terrain",privateTerrain},std::string(64,'0')};
    Check(!ParseContract(ToJSON(replacement).dump(), replacement, error) &&
          error.find("terrain asset replacement") != std::string::npos, error);
    auto restricted = game;
    auto denied = contract;
    denied.additions.erase("terrain");
    restricted.Settings().modContract = ToJSON(denied).dump();
    RejectInstall(restricted, package, "addition type denied");

    // Keep the native file as a standalone export so eager scene validation
    // cannot mask a missing inventory check.
    auto orphan = package;
    std::string empty;
    Check(SaveSceneToString(Scene{}, empty), "serialize empty scene");
    ReplacePayload(orphan, scenePath, empty);
    auto invalid = orphan;
    auto damaged = invalid.files.at(terrainPath);
    damaged.back() ^= 1;
    ReplacePayload(invalid, terrainPath, damaged);
    RejectInstall(game, invalid, "sample page checksum");
    invalid = orphan;
    invalid.manifest.imports.erase(invalid.manifest.imports.begin());
    RejectInstall(game, invalid, "undeclared/private/missing");
    auto wrongType = source;
    wrongType.materialDetail.normalTexture = anchor;
    invalid = orphan;
    ReplacePayload(invalid, terrainPath, Encode(wrongType));
    RejectInstall(game, invalid, "terrain material requires a texture");
    invalid = orphan;
    ReplacePayload(invalid, terrainPath, Encode(TerrainV2::Create(133, 129, 1, 4)));
    RejectInstall(game, invalid, "active chunk budget");
    PlanetSettings planet;
    planet.radius = 1000;
    TerrainV2::Source projected;
    TerrainV2::PlanetChart chart;
    Check(TerrainV2::CreatePlanetChart(PlanetSurface(planet), {2,4,8,8}, 32, projected, chart, error), error);
    projected.version = 3;
    projected.chart = chart;
    invalid = orphan;
    ReplacePayload(invalid, terrainPath, Encode(projected));
    RejectInstall(game, invalid, "projected terrain additions");

    Scene instance;
    SceneObjectId instanceId;
    Check(InstantiatePrefab(instance, prefab, anchor, {}, instanceId, error), error);
    instance.Find(instanceId)->prefabOverrides["terrain.asset"] = "\"" + privateTerrain + "\"";
    std::string overridden;
    Check(SaveSceneToString(instance, overridden), "serialize prefab override");
    invalid = package;
    ReplacePayload(invalid, scenePath, overridden);
    RejectInstall(game, invalid, "undeclared terrain prefab override");

    Check(InstallForGame(game, package, error), error);
    std::string storeRoot;
    Check(GameModDirectory(contract, storeRoot, error), error);
    Store store(storeRoot);
    Check(store.Enable(contract, draft.id, draft.version, package.hash, false, error), error);
    CheckDependent(game, contract, store, root, archive, package, prefab, anchor, terrain.id);
    PlayTerrain(game, package, store, scenePath, owner.id, terrain.id);
    game.SetModSession({});
    Check(store.Remove(draft.id, draft.version, package.hash, error), error);
    Check(PrepareSession(game, false, error) && !game.ModSession(), "removed mod still selected");
    base.Scan(game.RootDir(), game.AssetsDir());
    Check(!base.Find(terrain.id) && base.Find(privateTerrain), "removal crossed asset ownership");
    JobSystem jobs(2);
    ResourceManager resources(nullptr, &base, &jobs);
    auto session = std::make_shared<SceneSession>(game, game.StartupScenePath());
    auto world = std::make_unique<RuntimeWorld>();
    world->ConfigureProject(game.Settings());
    world->SetSceneControl(session);
    Check(world->Build(baseScene, &resources, error), error);
    auto* prior = world.get();
    InteractivePlay play;
    error = Slot("load", *session, resources, world, play);
    Check(error.find("mod loadout/contract mismatch") != std::string::npos && prior == world.get(),
          "removed mod slot admission: " + error);
    std::cout << "Removed version. Base session rejected the saved loadout before replacing its world.\n";
}
} // namespace

int main(int argc, char** argv) {
    try {
        const auto unique = std::to_string(Clock::now().time_since_epoch().count());
        const auto root = fs::temp_directory_path()/("judas-mod-terrain-" + unique);
#if defined(__linux__) && !defined(__ANDROID__)
        Check(setenv("XDG_DATA_HOME", (root/"profile").c_str(), 1) == 0, "isolate profile");
#endif
        Check(argc == 2, "usage: judas_mod_terrain_tests <docs-directory>");
        Run(root, unique, argv[1]);
        fs::remove_all(root);
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL " << e.what() << '\n';
        return 1;
    }
}
