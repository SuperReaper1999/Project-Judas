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
                 EntityId owner, const AssetId& asset, bool useBaseMap = false, float initial = 3) {
    std::string error;
    Check(PrepareSession(game, false, error) && game.ModSession(), error);
    const auto& assets = game.ModSession()->assets;
    const auto* record = assets.Find(asset);
    Check(record && record->owner == package.manifest.id && record->readOnly &&
          record->type == AssetType::Terrain, "effective terrain record lost ownership");
    const auto logical = useBaseMap ? scenePath : "Mods/" + package.manifest.id + "/" + scenePath;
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
    Check(std::abs(height() - initial) < .001f, "installed source height");
    sculpt();
    Check(std::abs(height() - (initial + 1)) < .001f, "raised terrain collision");
    InteractivePlay play;
    error = Slot("save", *session, resources, world, play);
    Check(error.empty(), error);
    sculpt();
    Check(std::abs(height() - (initial + 2)) < .001f, "second terrain edit");
    error = Slot("load", *session, resources, world, play);
    Check(error.empty(), error);
    Check(std::abs(height() - (initial + 1)) < .001f && world->RuntimeDefinition(owner)->landscape->asset == asset,
          "slot lost edited height or qualified identity");
    Check(Read(record->path) == package.files.at(package.manifest.assets.front().path),
          "runtime modified installed terrain bytes");
    Check(store.Disable(package.manifest.id, error), error);
    Check(!store.Remove(package.manifest.id, package.manifest.version, package.hash, error),
          "removed a leased version");
    Check(std::abs(height() - (initial + 1)) < .001f, "disabled loadout changed the running session");
    play.End();
    std::cout << "Collision metres: authored " << initial << ", edited " << initial + 1
              << ", edited again " << initial + 2 << ", restored " << height() << ". "
              << "Disabled session retained its terrain lease.\n";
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
void RejectMeadowSave(Project& game, const AssetDatabase& assets, const Scene& meadow) {
    std::string error;
    JobSystem jobs(2);
    ResourceManager resources(nullptr, &assets, &jobs);
    auto session = std::make_shared<SceneSession>(game, game.StartupScenePath());
    auto world = std::make_unique<RuntimeWorld>();
    world->ConfigureProject(game.Settings());
    world->SetSceneControl(session);
    Check(world->Build(meadow, &resources, error), error);
    auto* prior = world.get();
    InteractivePlay play;
    error = Slot("load", *session, resources, world, play);
    Check(error.find("mod loadout/contract mismatch") != std::string::npos && prior == world.get(),
          "incompatible terrain slot admission: " + error);
    const auto hit = world->Physics().Raycast({0,12,0}, {0,-1,0}, 24);
    Check(hit.hit && std::abs(hit.point.y - 3) < .001f, "rejected save changed collision");
}

void RunReplacement(const fs::path& root, const std::string& unique, const std::string& docs,
                    bool leaveInstalled, bool heights = false) {
    std::string error;
    Project game, mod;
    Check(Project::CreateNew((root/"game").string(), "Meadow " + unique, game, error), error);
    auto source = TerrainV2::Create(heights ? 81 : 33, 33, 1);
    std::fill(source.heights.begin(), source.heights.end(), 3.f);
    source.heights.front() = 3.25f;
    source.weights.front() = {.75f,.25f,0,0};
    source.layerColours[0] = {.05f,.65f,.08f};
    source.layerSurfaces[0] = "grass";
    if (!heights) source.edits.push_back({TerrainV2::Edit::Kind::Remove, {12,3,12}, 1.25f});
    auto original = Encode(source);
    auto terrainPath = game.Resolve("Assets/meadow.judasterrain");
    Write(terrainPath, original);
    AssetDatabase base;
    base.Scan(game.RootDir(), game.AssetsDir());
    AssetRecord target;
    Check(base.Track(terrainPath, target, error), error);
    AssetRecord neighbor;
    const auto neighborPath = game.Resolve("Assets/neighbor.judasterrain");
    if (heights) {
        Write(neighborPath, original);
        Check(base.Track(neighborPath, neighbor, error), error);
    }
    game.Settings().startupScene = "Scenes/meadow.judas";
    Scene meadow;
    auto& field = meadow.CreateObject("Meadow");
    field.body.emplace();
    field.render.emplace().color = {1,1,1};
    field.landscape = SceneLandscapeSettings{target.id};
    const auto owner = field.id;
    if (leaveInstalled) {
        // Desktop observers use a fixed view and a moving body to distinguish
        // a cold restoration from a fresh launch of the same landscape.
        const auto cameraPath = game.Resolve("Assets/view.js");
        Write(cameraPath, R"(import { world } from 'judas';
export default class {
    presentationUpdate() {
        world.setView({position:{x:0,y:10,z:12},rotation:{w:.9659258,x:-.258819,y:0,z:0}},60);
    }
})");
        AssetRecord camera;
        Check(base.Track(cameraPath, camera, error), error);
        meadow.CreateObject("View").scripts.push_back({1,camera.id});
        auto& probe = meadow.CreateObject("Save probe");
        probe.transform.position = {-6,8,-3};
        probe.body.emplace().motion = SceneBodyMotion::Dynamic;
        probe.body->initialLinearVelocity = {1,0,0};
        if (heights) {
            auto& gravity = meadow.CreateObject("Probe gravity").gravity.emplace();
            gravity.kind = SceneGravityKind::Uniform;
            gravity.regionRadius = 32;
        }
    }
    Check(SaveSceneToFile(meadow, game.StartupScenePath(), error), error);
    const auto mapBytes = Read(game.StartupScenePath());

    Contract contract;
    contract.enabled = true;
    contract.game = "meadow-" + unique;
    contract.version = contract.gameVersion = "1.0.0";
    contract.registries = RegistryIdentity(game);
    contract.additions = {"scene","terrain"};
    auto revision = SceneFingerprintSha256(original);
    contract.replacements["meadow"] = {{"terrain",target.id},revision,{{"terrain",heights ? "interior-heights" : "appearance-only"}}};
    game.Settings().modContract = ToJSON(contract).dump();
    Check(game.Save(error), error);
    const auto projectBytes = Read(game.ProjectFile());
    const auto kit = (root/"kit").string();
    Check(ExportKit(game, kit, docs, error), error);
    Check(NewModProject(kit, (root/"mod").string(), "autumn", mod, error), error);
    Manifest draft;
    auto draftPath = mod.Resolve("mod.json");
    Check(ParseManifest(Read(draftPath), draft, error, true), error);
    AssetDatabase author;
    Check(OpenAuthorAssets(mod, author, error), error);
    TerrainV2::Source replacement;
    Check(TerrainV2::LoadAsset(mod.Resolve("Kit/Assets/meadow.judasterrain"), replacement, error), error);
    Check(Encode(replacement) == original, "kit did not preserve the pinned source");
    if (heights) {
        Check(!fs::exists(mod.Resolve("Kit/Assets/neighbor.judasterrain")), "kit leaked unrelated terrain");
        // A raised plateau across the centre, with a second change on the
        // first column of the short final page (global x=64).
        for (unsigned z = 10; z <= 22; ++z)
            for (unsigned x = 32; x <= 48; ++x)
                replacement.heights[z * source.samplesX + x] = 5;
        replacement.heights[16 * source.samplesX + 64] = 2;
    } else {
        replacement.layerColours[0] = {.9f,.08f,.32f};
        replacement.materialDetail.roughness[0] = .5f;
    }
    const std::string path = "Assets/autumn.judasterrain";
    Write(mod.Resolve(path), Encode(replacement));
    AssetRecord provider;
    Check(author.Track(mod.Resolve(path), provider, error), error);
    draft.replacements.push_back({"meadow",revision,{"terrain",provider.id}});
    Write(draftPath, ToJSON(draft).dump());
    Package package;
    Check(AuthorPackage(mod, draft, package, error), error);
    const auto archive = (root/"autumn.judasmod").string();
    Check(WritePackage(archive, package, error) && ReadPackage(archive, package, error), error);
    Check(InstallForGame(game, package, error), error);
    std::string directory;
    Check(GameModDirectory(contract, directory, error), error);
    Store store(directory);
    Check(store.Enable(contract, draft.id, draft.version, package.hash, false, error), error);

    Check(PrepareSession(game, false, error) && game.ModSession(), error);
    const auto* active = game.ModSession().get();
    const auto* alias = active->assets.Find(target.id);
    const auto* owned = active->assets.Find(provider.id);
    Check(alias && owned && alias->id == target.id && owned->id != target.id &&
          alias->path == owned->path && alias->readOnly && owned->readOnly &&
          alias->owner == draft.id && owned->owner == draft.id, "effective terrain owner/alias mismatch");
    TerrainV2::Source effective;
    Check(TerrainV2::LoadAsset(alias->path, effective, error), error);
    Check(Encode(effective) == Encode(replacement), "replacement appearance or source state lost");
    if (heights) {
        const auto* other = active->assets.Find(neighbor.id);
        Check(other && other->owner.empty() && other->path == neighborPath && Read(other->path) == original,
              "replacement captured an unrelated asset with identical bytes");
    }
    if (leaveInstalled) return;

    WorldRegion region;
    region.id = "meadow";
    region.scene = game.Settings().startupScene;
    PreparedWorldRegion prepared;
    Check(PrepareWorldRegion(region, game, active->assets, prepared, error), error);
    TerrainV2::AssetPages pages;
    Check(pages.Open(owned->path, error), error);
    const auto& preparedTerrain = prepared.terrains.at(owner);
    Check(preparedTerrain && preparedTerrain->asset == target.id &&
          preparedTerrain->fingerprint == pages.Index().fingerprint,
          "base region lost its stable terrain ID or selected provider fingerprint");

    const auto reject = [&](const TerrainV2::Source& incompatible, const std::string& reason) {
        auto invalid = package;
        ReplacePayload(invalid, path, Encode(incompatible));
        RejectInstall(game, invalid, reason);
    };
    auto incompatible = replacement;
    incompatible.spacing = .75f;
    reject(incompatible, "geometry");
    incompatible = replacement;
    if (heights) incompatible.edits.push_back({TerrainV2::Edit::Kind::Remove, {0,3,0}, 1});
    else incompatible.edits.clear();
    reject(incompatible, heights ? "volume edits" : "authored edits");
    incompatible = replacement;
    incompatible.layerSurfaces[0] = "stone";
    reject(incompatible, "surface labels");
    incompatible = replacement;
    incompatible.weights[16 * source.samplesX + 16] = {0,1,0,0};
    reject(incompatible, "weights");
    if (heights) {
        incompatible = replacement;
        incompatible.layerColours[0].x = .7f;
        reject(incompatible, "materials");
        incompatible = replacement;
        incompatible.heights[16 * source.samplesX + 79] += 1;
        reject(incompatible, "boundary heights");
        incompatible = replacement;
        incompatible.heights[32 * source.samplesX + 64] += 1;
        reject(incompatible, "boundary heights");

        auto staleRequest = package;
        staleRequest.manifest.replacements.front().revision = std::string(64,'0');
        RejectInstall(game, staleRequest, "revision/type mismatch");
        auto malformed = contract;
        malformed.replacements.at("meadow").interface["extra"] = true;
        Check(!ParseContract(ToJSON(malformed).dump(), malformed, error), "accepted ambiguous terrain grant");

        auto conflict = package;
        auto& rival = conflict.manifest;
        rival.id = "winter";
        auto& asset = rival.assets.front();
        asset.id = QualifiedAsset(rival.game, rival.id, asset.local);
        rival.replacements.front().provider.value = asset.id;
        std::string bytes;
        Check(EncodePackage(conflict, bytes, error) && DecodePackage(bytes, conflict, error), error);
        Check(InstallForGame(game, conflict, error), error);
        Check(!store.Enable(contract, "winter", draft.version, conflict.hash, false, error) &&
              error.find("replacement conflict") != std::string::npos, "competing terrain grant: " + error);
        Check(store.Remove("winter", draft.version, conflict.hash, error), error);
        std::cout << "Rejected competing terrain providers before selection.\n";
    }
    const std::string reason = heights ? "boundary heights" : "heights or weights";
    incompatible = replacement;
    incompatible.heights.front() += .5f;
    reject(incompatible, reason);
    Write(mod.Resolve(path), Encode(incompatible));
    Package rejected;
    Check(!AuthorPackage(mod, draft, rejected, error) && error.find(reason) != std::string::npos,
          "kit-bound publication accepted an incompatible source: " + error);

    auto foreign = package;
    foreign.manifest.replacements.front().provider.value = target.id;
    std::string bytes;
    Check(!EncodePackage(foreign, bytes, error) && error.find("invalid replacement provider") != std::string::npos,
          "replacement accepted a provider outside the publishing mod");
    std::vector<Installed> installed;
    std::vector<Loadout> selected;
    Check(store.List(installed, selected, error) && installed.size() == 1 && selected.size() == 1 &&
          installed.front().hash == package.hash && selected.front().hash == package.hash,
          "invalid provider changed the installed or selected package");

    // Compose into an existing view just as an authoring client may do. A
    // rejected provider must leave both the aliases and their lease intact.
    Session previous = *active;
    auto candidate = active->snapshot;
    const auto badPath = root/"different.judasterrain";
    Write(badPath, Encode(incompatible));
    candidate.files.at(draft.id + ":" + path) = badPath.string();
    Check(!ComposeContent(game, contract, candidate, base, {}, previous, error) &&
          error.find(reason) != std::string::npos &&
          previous.assets.Find(target.id) && previous.assets.Find(target.id)->path == owned->path &&
          previous.snapshot.files == active->snapshot.files, "failed composition altered previous view: " + error);
    previous = {};
    candidate = {};

    auto stale = contract;
    stale.replacements["meadow"].revision = std::string(64,'0');
    Check(!ComposeContent(game, stale, active->snapshot, base, {}, previous, error) &&
          error.find("another base revision") != std::string::npos, "base hash preflight: " + error);
    game.Settings().modContract = ToJSON(stale).dump();
    Check(!PrepareSession(game, false, error) && game.ModSession().get() == active,
          "failed refresh discarded the prior effective session");
    game.Settings().modContract = ToJSON(contract).dump();
    PlayTerrain(game, package, store, game.Settings().startupScene, owner, target.id, true, heights ? 5 : 3);
    game.SetModSession({});
    if (heights) {
        // Even the same mod ID/version with different authorized heights
        // must not inherit the first provider's saved sculpt.
        auto alternate = package;
        ReplacePayload(alternate, path, original);
        Check(EncodePackage(alternate, bytes, error) && DecodePackage(bytes, alternate, error), error);
        Check(InstallForGame(game, alternate, error), error);
        Check(store.Enable(contract, draft.id, draft.version, alternate.hash, false, error), error);
        Check(PrepareSession(game, false, error) && game.ModSession(), error);
        RejectMeadowSave(game, game.ModSession()->assets, meadow);
        game.SetModSession({});
        Check(store.Disable(draft.id, error) && store.Remove(draft.id, draft.version, alternate.hash, error), error);
        Check(Read(neighborPath) == original, "unrelated source changed");
        std::cout << "Changed package hash rejected the saved edit and retained 3 m collision.\n";
    }
    Check(store.Remove(draft.id, draft.version, package.hash, error), error);
    Check(PrepareSession(game, false, error) && !game.ModSession(), "provider still selected");
    base.Scan(game.RootDir(), game.AssetsDir());
    Check(base.Find(target.id) && base.Find(target.id)->owner.empty() && !base.Find(provider.id) &&
          Read(game.ProjectFile()) == projectBytes && Read(terrainPath) == original && Read(game.StartupScenePath()) == mapBytes,
          "removal changed the base source or map");
    RejectMeadowSave(game, base, meadow);
    std::cout << "Restored the base meadow and retained its original map and terrain bytes.\n";
}
} // namespace

int main(int argc, char** argv) {
    try {
        const auto unique = std::to_string(Clock::now().time_since_epoch().count());
        const bool heights = argc == 4 && std::string(argv[2]) == "--stage-heights";
        const bool stage = heights || (argc == 4 && std::string(argv[2]) == "--stage-replacement");
        Check(argc == 2 || stage, "usage: judas_mod_terrain_tests <docs-directory> [--stage-replacement|--stage-heights new-directory]");
        const auto root = stage ? fs::absolute(argv[3]) : fs::temp_directory_path()/("judas-mod-terrain-" + unique);
        Check(!fs::exists(root), "fixture path already exists");
#if defined(__linux__) && !defined(__ANDROID__)
        Check(setenv("XDG_DATA_HOME", (root/"profile").c_str(), 1) == 0, "isolate profile");
#endif
        if (stage) {
            RunReplacement(root, unique, argv[1], true, heights);
            return 0;
        }
        Run(root/"addition", unique, argv[1]);
        RunReplacement(root/"replacement", unique, argv[1], false);
        RunReplacement(root/"heights", unique + "-h", argv[1], false, true);
        fs::remove_all(root);
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL " << e.what() << '\n';
        return 1;
    }
}
