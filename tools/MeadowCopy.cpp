// Linux offline utility. No alternate admission path in the game.
#include "GamePackage.h"
#include "InteractivePlay.h"
#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "SaveEvolution.h"
#include "SaveService.h"
#include "SceneSerialization.h"
#include "SceneSession.h"
#include "WorldPersistence.h"
#include "modding/ModRuntime.h"
#include "terrain/TerrainAsset.h"
#include "terrain/TerrainMetadata.h"
#include "terrain/TerrainPersistence.h"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <thread>

namespace {
using namespace JudasMods;
namespace fs = std::filesystem;

void Check(bool ok, const std::string& reason) {
    if (!ok) throw std::runtime_error(reason);
}

// Only the standalone process changes its profile. Paths to the real input
// and output were pinned before this point. Preview cache and validation slots
// live under a fresh private directory, never in the game profile.
struct Scratch {
    fs::path root;
    Scratch() {
        auto pattern = (fs::absolute(fs::temp_directory_path())/"judas-check-XXXXXX").string();
        Check(mkdtemp(pattern.data()), "scratch: cannot create private directory");
        root = pattern;
    }
    ~Scratch() {
        std::error_code ec;
        fs::remove_all(root, ec);
        if (ec) std::cerr << "scratch cleanup failed: " << root << '\n';
    }
};

std::shared_ptr<Package> InstalledPackage(ContentStorage& files, const std::vector<Installed>& index,
                                         const Loadout& key) {
    auto it = std::find_if(index.begin(), index.end(), [&](const Installed& entry) {
        return entry.id == key.id && entry.version == key.version && entry.hash == key.hash;
    });
    Check(it != index.end(), "missing-provider: " + key.id + " " + key.version);
    std::string bytes, error;
    auto package = std::make_shared<Package>();
    Check(files.Read(it->file, bytes, Limits::Package, error) && DecodePackage(bytes, *package, error), error);
    auto& m = package->manifest;
    Check(package->hash == key.hash && m.id == key.id && m.version == key.version,
          "provider-integrity: index disagrees with archive");
    Check(!m.executable && m.dependencies.empty() && m.imports.empty() && m.exports.empty() &&
          m.contributions.empty() && m.assets.size() == 1 && m.assets.front().type == "terrain" &&
          m.replacements.size() == 1 && m.replacements.front().provider.value == m.assets.front().id,
          "unsupported-provider: need one data-only terrain replacement without dependencies");
    return package;
}

void ComparePackages(const Package& from, const Package& to) {
    auto expected = from.manifest;
    const auto& actual = to.manifest;
    std::array<unsigned,3> a{}, b{};
    Check(ParseVersion(expected.version, a) && ParseVersion(actual.version, b) && a < b,
          "version: need a newer revision");
    expected.version = actual.version;
    const auto& path = expected.assets.front().path;
    for (auto& file : expected.files) {
        if (file.path != path) continue;
        auto it = std::find_if(actual.files.begin(), actual.files.end(),
                               [&](const Inventory& item) { return item.path == path; });
        Check(it != actual.files.end(), "ownership: changed terrain path");
        file = *it;
    }
    Check(ToJSON(expected) == ToJSON(actual),
          "ownership: changed provider, target, revision, scene inventory or other manifest fields");
    for (const auto& [name, bytes] : from.files)
        if (name != path) Check(to.files.at(name) == bytes, "content: changed non-terrain file " + name);

    // Require exact native bytes after changing ONLY the first layer colour.
    // This is deliberately narrower than the contract's appearance interface.
    TerrainV2::Source source, target;
    std::string error;
    std::vector<uint8_t> encoded;
    Check(TerrainV2::DecodeAsset(from.files.at(path), source, error) &&
          TerrainV2::DecodeAsset(to.files.at(path), target, error), error);
    auto canonical = [&](const std::string& bytes) {
        Check(TerrainV2::EncodeAsset(source, encoded, error), error);
        return std::string(encoded.begin(), encoded.end()) == bytes;
    };
    Check(canonical(from.files.at(path)), "terrain: noncanonical source");
    Check(source.layerColours[0] != target.layerColours[0], "terrain: no colour change");
    source.layerColours[0] = target.layerColours[0];
    Check(canonical(to.files.at(path)), "terrain: change beyond first layer colour");
}

struct View {
    Project project;
    std::string content;
    TerrainV2::AssetIndex index;
};

View Compose(const Project& game, const Contract& contract, const AssetDatabase& base,
             Store& cache, const std::shared_ptr<Package>& package, const AssetId& target) {
    View view;
    view.project = game;
    std::string error;
    Snapshot snapshot;
    auto session = std::make_shared<Session>();
    Check(cache.Preview(contract, {{package,{}}}, snapshot, error) &&
          ComposeContent(game, contract, snapshot, base, {}, *session, error), error);
    const auto& m = package->manifest;
    auto alias = session->assets.Find(target);
    auto provider = session->assets.Find(m.assets.front().id);
    Check(alias && provider && alias->owner == m.id && provider->owner == m.id &&
          alias->path == provider->path && alias->readOnly && provider->readOnly,
          "ownership: effective alias mismatch");
    TerrainV2::AssetPages pages;
    Check(pages.Open(alias->path, error), error);
    view.index = pages.Index();
    view.project.SetModSession(session);
    SceneSession scenes(view.project, game.StartupScenePath());
    Check(ComputeSaveContentFingerprint(view.project, session->assets, scenes.Scenes(),
                                        view.content, error), error);
    return view;
}

void CheckOwner(const Scene& scene, EntityId owner, const AssetId& asset) {
    auto object = scene.Find(owner);
    Check(scene.Objects().size() == 1 && object && object->landscape &&
          object->landscape->asset == asset && object->scripts.empty(),
          "ownership: require one script-free base landscape with the saved entity and asset");
}

struct Landscape {
    EntityId owner{};
    std::string reference;
};

Landscape Rebind(GameSnapshot& save, const AssetId& asset, const View& from, const View& to) {
    using namespace TerrainV2;
    Check(save.participants.count("runtime-terrain") == 1, "terrain: missing runtime participant");
    auto& chunk = save.participants.at("runtime-terrain");
    SaveArchive outer(chunk.data);
    uint32_t n = 0;
    Landscape landscape;
    outer(n, landscape.owner, landscape.reference);
    outer.Finish();
    auto& ref = landscape.reference;
    Check(chunk.version == 1 && n == 1 && IsReferenceSnapshot(ref),
          "terrain: need one native terrain reference");
    Scene authored, saved;
    std::string error;
    Check(LoadSceneFromFile(from.project.StartupScenePath(), authored, error) &&
          WorldPersistence::SceneFrom(save.participants, saved, error), error);
    CheckOwner(authored, landscape.owner, asset);
    CheckOwner(saved, landscape.owner, asset);

    SaveArchive in(ref.substr(ReferenceMagic.size()));
    std::string id, digest, metadata;
    in(id, digest, metadata);
    Check(id == asset && digest == from.index.fingerprint, "terrain: saved source mismatch");
    Check(metadata == SerializeMetadata(from.index.metadata),
          "terrain: runtime metadata or journal differs from authored base");
    const auto tail = in.bytes.substr(in.position);
    if (ref.compare(0, 8, RasterReferenceMagic) == 0) {
        RasterChanges changes;
        in(changes);
        Check(changes.size() <= MaximumRasterChanges, "terrain: too many raster edits");
    }
    in.Finish();
    SaveArchive out, result;
    digest = to.index.fingerprint;
    metadata = SerializeMetadata(to.index.metadata);
    out(id, digest, metadata);
    ref = ref.substr(0, ReferenceMagic.size()) + out.bytes + tail;
    result(n, landscape.owner, ref);
    chunk.data = std::move(result.bytes);
    return landscape;
}

void ColdLoad(const View& view, const GameSnapshot& snapshot, const std::string& slot,
              const Landscape& expected) {
    std::string root, error;
    Check(PackageSaveDirectory({"",snapshot.project}, root, error), error);
    SaveStorage storage(root + "/Slots");
    Check(storage.Write(slot, snapshot, error, true), error);
    JobSystem jobs(2);
    ResourceManager resources(nullptr, &view.project.ModSession()->assets, &jobs);
    auto session = std::make_shared<SceneSession>(view.project, view.project.StartupScenePath());
    auto world = std::make_unique<RuntimeWorld>();
    world->ConfigureProject(view.project.Settings());
    world->SetSceneControl(session);
    Scene scene;
    Check(LoadSceneFromFile(view.project.StartupScenePath(), scene, error) &&
          world->Build(scene, &resources, error), error);
    InteractivePlay play;
    auto* saves = session->Saves(resources);
    auto request = saves->Request("load", slot, "", "{}", error);
    Check(request != 0, error);
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    for (;;) {
        resources.Pump();
        saves->Advance(world, play, error);
        auto status = saves->Status(request);
        Check(status && std::chrono::steady_clock::now() < deadline, "cold-load: unavailable or timed out");
        Check(status->state != "failed", slot + " cold-load: " + status->error);
        if (status->state == "completed") {
            Check(!status->recovered && !status->migrated, "cold-load: expected exact primary");
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::string restored;
    Check(world->CaptureRuntimeTerrain(expected.owner, restored, error), error);
    Check(restored == expected.reference, "cold-load: terrain did not round-trip exactly");
    play.End();
}

void Run(const std::string& file, const std::string& source, const std::string& output,
         const std::string& pin, bool copy) {
    Check(SaveStorage::ValidSlot(source) && (!copy || (SaveStorage::ValidSlot(output) && source != output)),
          "destination: need valid distinct slot IDs");
    Project game;
    std::string error, profile, mods;
    Check(game.Load(fs::absolute(file).string(), error), error);
    const auto& settings = game.Settings();
    Check(settings.saveMode == "world" && !settings.saveIdentity.empty() &&
          settings.worldManifest.empty() && !fs::exists(fs::path(game.RootDir())/kGamePackageMarker),
          "project: require unpackaged world, stable save identity and no streaming");
    Contract contract;
    Check(ParseContract(settings.modContract, contract, error) &&
          GameModDirectory(contract, mods, error) &&
          PackageSaveDirectory({"",settings.saveIdentity}, profile, error), error);
    Check(contract.registries == RegistryIdentity(game), "contract: registry changed");
    const std::string slots = profile + "/Slots";
    const std::string path = slots + "/" + source + ".save";
    std::string original;
    GameSnapshot save;
    Check(ReadRegularContentFile(path, original, SaveArchive::Limit, error) &&
          DecodeGameSnapshot(original, save, error), error);
    Check(save.contentVersion && save.project == settings.saveIdentity && save.scene == settings.startupScene &&
          !save.modContext.empty() && EncodeGameSnapshot(save) == original,
          "source: need canonical v4 modded primary from this project and startup scene");
    Check(save.participants.count("scripts") && save.participants.count("streaming"),
          "source: missing scripts or streaming participant");
    const auto& scripts = save.participants.at("scripts");
    const auto& stream = save.participants.at("streaming");
    Check(scripts.version == 1 && scripts.data == std::string(4,'\0'), "scripts: saved script state");
    Check(stream.version == 1 && stream.data == std::string(1,'\0'), "streaming: unsupported composition");
    auto context = AuthoringJSON::parse(save.modContext);
    auto& active = context.at("active");
    Check(active.is_array() && active.size() == 1, "loadout: require one saved provider");
    Loadout key{active[0].at("id"),active[0].at("version"),active[0].at("sha256"),{}};

    ContentStorage transaction(mods), files(mods + "/Installed");
    auto lock = transaction.Exclusive(".store-lock", error);
    Check(bool(lock), error);
    std::vector<Installed> index;
    std::vector<Loadout> selected;
    Check(Store(mods).List(index, selected, error), error);
    Check(selected.size() == 1 && selected.front().id == key.id,
          "loadout: removed, changed or conflicting provider");
    const auto& next = selected.front();
    Check(next.trustedHash.empty(), "loadout: trusted executable selection outside supported scope");
    Check(!copy || next.hash == pin, "destination: selected provider differs from requested hash");
    auto before = InstalledPackage(files, index, key);
    auto after = InstalledPackage(files, index, next);
    ComparePackages(*before, *after);
    const auto& request = before->manifest.replacements.front();
    auto policy = contract.replacements.find(request.target);
    Check(policy != contract.replacements.end() && policy->second.revision == request.revision &&
          policy->second.target.kind == "terrain" &&
          policy->second.interface == JSON{{"terrain","appearance-only"}},
          "contract: terrain target or revision mismatch");
    const auto& asset = policy->second.target.value;
    AssetDatabase base;
    base.Scan(game.RootDir(), game.AssetsDir());
    for (auto& [id, record] : base.Records())
        Check(record.type != AssetType::Script && record.type != AssetType::Prefab,
              "scripts: script or prefab ownership outside supported scope");

    Scratch scratch;
    Check(setenv("XDG_DATA_HOME", scratch.root.c_str(), 1) == 0, "scratch: cannot isolate cold loads");
    Store cache((scratch.root/"preview").string());
    auto from = Compose(game, contract, base, cache, before, asset);
    auto to = Compose(game, contract, base, cache, after, asset);
    GameSnapshot candidate;
    std::string report;
    Check(EvolveSave(settings.saveEvolution, from.content, ModSaveContext(from.project), save,
                     false, candidate, report, error), error);
    Check(save.modContext == ModSaveContext(from.project), "source: noncanonical mod context");
    auto rebound = Rebind(candidate, asset, from, to);
    candidate.modContext = ModSaveContext(to.project);
    candidate.content = to.content;
    SaveArchive terrain(save.participants.at("runtime-terrain").data);
    uint32_t count = 0;
    Landscape prior;
    terrain(count, prior.owner, prior.reference);
    ColdLoad(from, save, "before", prior);
    ColdLoad(to, candidate, "after", rebound);
    std::cout << "eligible " << key.id << " " << key.version << " -> " << next.version
              << "\nsource package " << key.hash << "\ntarget package " << next.hash
              << "\nowner " << rebound.owner << " asset " << asset
              << "\nsource and candidate cold loads exact\n";
    if (!copy) return;
    std::string unchanged;
    Check(ReadRegularContentFile(path, unchanged, SaveArchive::Limit, error) && unchanged == original,
          "source: primary changed during preflight");
    SaveStorage destination(slots);
    Check(destination.Write(output, candidate, error, true), error);
    std::cout << "created " << output << '\n';
}
} // namespace

int main(int argc, char** argv) {
    try {
        const bool copy = argc == 6 && std::string(argv[3]) == "--copy";
        Check(copy || (argc == 4 && std::string(argv[3]) == "--check"),
              "usage: judas_meadow_copy GAME.judasproj SOURCE (--check | --copy NEW_SLOT TARGET_SHA256)");
        Run(argv[1], argv[2], copy ? argv[4] : "", copy ? argv[5] : "", copy);
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "refused: " << ex.what() << '\n';
        return 1;
    }
}
