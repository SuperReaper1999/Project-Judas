#include "InteractivePlay.h"
#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "SaveService.h"
#include "SceneFingerprint.h"
#include "SceneSerialization.h"
#include "SceneSession.h"
#include "authoring/ModAuthoring.h"
#include "terrain/TerrainAsset.h"
#include "terrain/TerrainBrush.h"
#include "terrain/TerrainPersistence.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

namespace {
using namespace JudasMods;
using Clock = std::chrono::steady_clock;
namespace fs = std::filesystem;

void Check(bool ok, const std::string& reason) {
    if (!ok) throw std::runtime_error(reason);
}
std::string Read(const fs::path& path) {
    std::ifstream f(path, std::ios::binary);
    Check(bool(f), "read " + path.string());
    return {std::istreambuf_iterator<char>(f), {}};
}
void Write(const fs::path& path, const std::string& bytes) {
    std::ofstream f(path, std::ios::binary);
    Check(bool(f.write(bytes.data(), bytes.size())), "write " + path.string());
}
std::string Encode(const TerrainV2::Source& source) {
    std::string error;
    std::vector<uint8_t> bytes;
    Check(TerrainV2::EncodeAsset(source, bytes, error), error);
    return {bytes.begin(), bytes.end()};
}

// Every call starts a fresh session and world with the actual selected packages.
fs::path Play(Project game, EntityId owner, const std::string& slot, bool reject = false) {
    std::string error;
    Check(PrepareSession(game, false, error) && game.ModSession(), error);
    JobSystem jobs(2);
    ResourceManager resources(nullptr, &game.ModSession()->assets, &jobs);
    auto session = std::make_shared<SceneSession>(game, game.StartupScenePath());
    auto world = std::make_unique<RuntimeWorld>();
    world->ConfigureProject(game.Settings());
    world->SetSceneControl(session);
    Scene scene;
    Check(LoadSceneFromFile(game.StartupScenePath(), scene, error) && world->Build(scene, &resources, error), error);
    auto height = [&] {
        auto hit = world->Physics().Raycast({0,12,0}, {0,-1,0}, 24);
        Check(hit.hit && world->EntityIdOfBody(hit.body) == owner, "terrain ownership");
        return hit.point.y;
    };
    Check(std::abs(height() - 3) < .001f, "wrong authored height");
    const bool saving = slot.empty();
    if (saving) {
        TerrainV2::SurfaceBrush brush;
        brush.radius = 4;
        brush.strength = 1;
        Check(world->LiveTerrain().Surface(owner, {0,3,0}, brush, error) &&
              world->LiveTerrain().Wait(owner, error) && session->Set("orchard", "17", error), error);
    }
    InteractivePlay play;
    auto* saves = session->Saves(resources);
    auto* original = world.get();
    auto id = saves->Request(saving ? "save" : "load", saving ? "spring" : slot, "", "{}", error);
    Check(id != 0, error);
    auto deadline = Clock::now() + std::chrono::seconds(30);
    for (;;) {
        resources.Pump();
        saves->Advance(world, play, error);
        auto status = saves->Status(id);
        Check(status && Clock::now() < deadline, "timeout");
        if (status->state == "failed") {
            Check(reject && original == world.get() &&
                  status->error.find("mod loadout/contract mismatch") != std::string::npos, status->error);
            std::cout << "ordinary load refused original under new package\n";
            return saves->Root();
        }
        if (status->state == "completed") break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    Check(!reject && std::abs(height() - 4) < .001f && session->Get("orchard") == "17",
          "lost edited collision or session value");
    play.End();
    std::cout << (saving ? "saved" : "cold restored " + slot) << " 4m, orchard=17\n";
    return saves->Root();
}

void Run(const fs::path& root, const std::string& docs, const std::string& tool) {
    std::string error;
    Check(setenv("XDG_DATA_HOME", (root/"profile").c_str(), 1) == 0, "profile isolation");
    Project game, mod;
    Check(Project::CreateNew((root/"game").string(), "Orchard", game, error), error);
    auto source = TerrainV2::Create(33,33,1);
    std::fill(source.heights.begin(), source.heights.end(), 3.f);
    source.layerSurfaces[0] = "grass";
    const auto path = game.Resolve("Assets/field.judasterrain");
    Write(path, Encode(source));
    AssetDatabase base;
    base.Scan(game.RootDir(), game.AssetsDir());
    AssetRecord field;
    Check(base.Track(path, field, error), error);
    Scene scene;
    auto& object = scene.CreateObject("Field");
    object.body.emplace();
    object.landscape = SceneLandscapeSettings{field.id};
    const auto owner = object.id;
    game.Settings().startupScene = "Scenes/field.judas";
    Check(SaveSceneToFile(scene, game.StartupScenePath(), error), error);
    Contract contract;
    contract.enabled = true;
    contract.game = "orchard";
    contract.gameVersion = contract.version = "1.0.0";
    contract.registries = RegistryIdentity(game);
    contract.additions = {"scene","terrain"};
    auto revision = SceneFingerprintSha256(Read(path));
    contract.replacements["field"] = {{"terrain",field.id},revision,{{"terrain","appearance-only"}}};
    game.Settings().modContract = ToJSON(contract).dump();
    game.Settings().saveEvolution = R"({"format":1,"compatibility":"orchard","version":1,"sources":[],"steps":[]})";
    Check(game.Save(error), error);
    auto kit = (root/"kit").string();
    Check(ExportKit(game, kit, docs, error) &&
          NewModProject(kit, (root/"mod").string(), "seasons", mod, error), error);
    Manifest draft;
    Check(ParseManifest(Read(mod.Resolve("mod.json")), draft, error, true), error);
    AssetDatabase assets;
    Check(OpenAuthorAssets(mod, assets, error), error);
    auto terrain = mod.Resolve("Assets/orchard.judasterrain");
    source.layerColours[0] = {.1f,.6f,.2f};
    Write(terrain, Encode(source));
    AssetRecord provider;
    Check(assets.Track(terrain, provider, error), error);
    draft.replacements.push_back({"field",revision,{"terrain",provider.id}});
    std::string directory;
    Check(GameModDirectory(contract, directory, error), error);
    Store store(directory);
    auto enable = [&](const Package& p) {
        Check(store.Enable(contract,p.manifest.id,p.manifest.version,p.hash,false,error), error);
    };
    auto publish = [&](const std::string& version) {
        draft.version = version;
        Write(mod.Resolve("mod.json"), ToJSON(draft).dump());
        Write(terrain, Encode(source));
        Package p;
        Check(AuthorPackage(mod,draft,p,error) && InstallForGame(game,p,error), error);
        enable(p);
        return p;
    };
    auto spring = publish("1.0.0");
    auto slots = Play(game,owner,"");
    const auto original = Read(slots/"spring.save");
    source.layerColours[0] = {.8f,.4f,.1f};
    auto autumn = publish("1.1.0");
    Play(game,owner,"spring",true);
    auto invoke = [&](std::string input, std::string output, std::string hash, std::string reason) {
        auto log = root/"result.txt";
        std::cout.flush();
        auto child = fork();
        Check(child >= 0, "fork");
        if (!child) {
            if (!freopen(log.c_str(),"w",stdout) || dup2(STDOUT_FILENO,STDERR_FILENO) < 0) _exit(125);
            if (output.empty())
                execl(tool.c_str(),tool.c_str(),game.ProjectFile().c_str(),input.c_str(),"--check",nullptr);
            else
                execl(tool.c_str(),tool.c_str(),game.ProjectFile().c_str(),input.c_str(),"--copy",
                      output.c_str(),hash.c_str(),nullptr);
            _exit(126);
        }
        int status = 0;
        Check(waitpid(child,&status,0) == child, "wait");
        auto result = Read(log);
        std::cout << result;
        Check(WIFEXITED(status) && WEXITSTATUS(status) == (reason.empty() ? 0 : 1) &&
              result.find(reason) != std::string::npos, "expected " + reason + ", got " + result);
        Check(Read(slots/"spring.save") == original && !fs::exists(slots/"spring.previous") &&
              (reason == "nonregular slot" || !fs::exists(slots/"denied.save")), "source changed or rejected copy published");
    };
    invoke("spring","","","");
    Check(!fs::exists(slots/"autumn.save"), "check wrote output");
    invoke("spring","spring",autumn.hash,"distinct");
    invoke("spring","denied",spring.hash,"requested hash");
    invoke("spring","autumn",autumn.hash,"");
    const auto copied = Read(slots/"autumn.save");
    GameSnapshot a,b;
    Check(DecodeGameSnapshot(original,a,error) && DecodeGameSnapshot(copied,b,error), error);
    Check(a.content != b.content && a.modContext != b.modContext &&
          a.participants.at("runtime-terrain").data != b.participants.at("runtime-terrain").data,
          "expected rebind");
    auto raster = [](const GameSnapshot& snapshot) {
        SaveArchive outer(snapshot.participants.at("runtime-terrain").data);
        uint32_t n = 0;
        EntityId id{};
        std::string ref,asset,digest,metadata;
        outer(n,id,ref);
        Check(ref.compare(0,8,TerrainV2::RasterReferenceMagic)==0,"missing sparse edits");
        SaveArchive in(ref.substr(8));
        in(asset,digest,metadata);
        return in.bytes.substr(in.position);
    };
    Check(raster(a) == raster(b), "changed sparse edit bytes");
    b.content = a.content;
    b.modContext = a.modContext;
    b.participants.at("runtime-terrain") = a.participants.at("runtime-terrain");
    Check(EncodeGameSnapshot(b) == original, "unrelated state changed");
    Play(game,owner,"autumn");
    invoke("spring","autumn",autumn.hash,"destination exists");
    Write(slots/"denied.previous",original);
    invoke("spring","denied",autumn.hash,"destination exists");
    Check(Read(slots/"denied.previous")==original, "backup changed");
    fs::remove(slots/"denied.previous");

    auto altered = a;
    altered.participants.at("scripts").data[0] = 1;
    Write(slots/"bad.save",EncodeGameSnapshot(altered));
    invoke("bad","denied",autumn.hash,"scripts:");
    altered = a;
    altered.participants.at("runtime-terrain").data[4] ^= 1;
    Write(slots/"bad.save",EncodeGameSnapshot(altered));
    invoke("bad","denied",autumn.hash,"ownership:");
    altered = a;
    altered.participants.at("streaming").data.front() = 1;
    Write(slots/"bad.save",EncodeGameSnapshot(altered));
    invoke("bad","denied",autumn.hash,"streaming:");
    altered = a;
    altered.contentVersion = 0;
    altered.compatibility.clear();
    Write(slots/"bad.save",EncodeGameSnapshot(altered));
    invoke("bad","denied",autumn.hash,"canonical v4");
    altered = a;
    auto& record = altered.participants.at("runtime-terrain").data;
    auto pos = record.find(TerrainV2::RasterReferenceMagic);
    Check(pos != std::string::npos,"no native reference");
    SaveArchive fields(record.substr(pos + 8));
    std::string asset,digest,metadata;
    fields(asset,digest,metadata);
    record.at(pos + 8 + fields.position - 1) ^= 1;
    Write(slots/"bad.save",EncodeGameSnapshot(altered));
    invoke("bad","denied",autumn.hash,"runtime metadata");
    altered = a;
    auto broken = EncodeGameSnapshot(altered);
    broken.back() ^= 1;
    Write(slots/"bad.save",broken);
    invoke("bad","denied",autumn.hash,"checksum");
    fs::create_symlink("spring.save", slots/"denied.save");
    // A refused write must preserve even an existing nonregular destination.
    invoke("spring","denied",autumn.hash,"nonregular slot");
    Check(fs::is_symlink(slots/"denied.save"), "link replaced");
    fs::remove(slots/"denied.save");
    const auto map = Read(game.StartupScenePath());
    Write(game.StartupScenePath(),map+"\n");
    invoke("spring","denied",autumn.hash,"Content fingerprint changed");
    Write(game.StartupScenePath(),map);
    const auto baseBytes = Read(path);
    Write(path,Encode(source));
    invoke("spring","denied",autumn.hash,"another base revision");
    Write(path,baseBytes);
    // A second valid installed provider cannot own the same replacement.
    auto rival = autumn;
    rival.manifest.id = "rival";
    auto& alt = rival.manifest.assets.front();
    alt.id = QualifiedAsset(contract.game, rival.manifest.id, alt.local);
    rival.manifest.replacements.front().provider.value = alt.id;
    std::string archive;
    Check(EncodePackage(rival,archive,error) && DecodePackage(archive,rival,error) &&
          InstallForGame(game,rival,error),error);
    Check(!store.Enable(contract,"rival",rival.manifest.version,rival.hash,false,error) &&
          error.find("replacement conflict")!=std::string::npos, "conflict passed resolution");
    auto list = fs::path(directory)/"Loadout/selected.json";
    auto valid = Read(list);
    auto conflicting = AuthoringJSON::parse(valid);
    conflicting["selected"].push_back({{"id","rival"},{"version",rival.manifest.version},
                                       {"sha256",rival.hash},{"trustedHash",""}});
    Write(list,conflicting.dump());
    invoke("spring","denied",autumn.hash,"conflicting provider");
    Write(list,valid);

    auto oldScene = Read(mod.StartupScenePath());
    Scene changed;
    changed.CreateObject("Extra orchard marker");
    Check(SaveSceneToFile(changed,mod.StartupScenePath(),error),error);
    auto changedScene = publish("1.1.1");
    invoke("spring","denied",changedScene.hash,"scene inventory");
    Write(mod.StartupScenePath(),oldScene);

    source.materialDetail.roughness[0] = .31f;
    auto other = publish("1.2.0");
    invoke("spring","denied",other.hash,"beyond first layer colour");
    source.heights[0] += .5f;
    Write(terrain,Encode(source));
    Package bad;
    Check(!AuthorPackage(mod,draft,bad,error) && error.find("heights or weights")!=std::string::npos,
          "geometry change passed authoring: "+error);
    // Exercise the CLI even for a package admitted only by the lower-level
    // store. Its inventory is self-consistent but the geometry is different.
    bad = autumn;
    bad.manifest.version = "1.3.0";
    auto& relative = bad.manifest.assets.front().path;
    auto raw = Read(terrain);
    bad.files.at(relative) = raw;
    for (auto& entry : bad.manifest.files) if (entry.path == relative) {
        entry.size = raw.size();
        entry.hash = SceneFingerprintSha256(raw);
    }
    Check(EncodePackage(bad,archive,error) && DecodePackage(archive,bad,error) &&
          store.Install(contract,bad,error),error);
    enable(bad);
    invoke("spring","denied",bad.hash,"beyond first layer colour");
    Check(store.Disable(draft.id,error),error);
    invoke("spring","denied",autumn.hash,"removed");
    enable(spring);
    Play(game,owner,"spring");
    enable(autumn);
    Check(store.Remove(draft.id,spring.manifest.version,spring.hash,error),error);
    invoke("spring","denied",autumn.hash,"missing-provider");
    Check(InstallForGame(game,spring,error),error);
    auto script = game.Resolve("Assets/new.js");
    Write(script,"export default class {}");
    AssetRecord tracked;
    Check(base.Track(script,tracked,error),error);
    invoke("spring","denied",autumn.hash,"scripts:");
    Check(Read(slots/"autumn.save")==copied && !fs::exists(slots/"autumn.previous"),"copy overwritten");
    std::cout << "original SHA-256 " << SceneFingerprintSha256(original)
              << "\ncopy SHA-256 " << SceneFingerprintSha256(copied)
              << "\nraster tail " << raster(a).size() << " bytes SHA-256 "
              << SceneFingerprintSha256(raster(a)) << '\n';
    std::cout << "source, output, unrelated participants and raster bytes preserved\n";
}
} // namespace

int main(int argc,char** argv) {
    try {
        Check(argc == 2, "usage: judas_meadow_copy_tests DOCS");
        auto root = fs::temp_directory_path()/("meadow-"+std::to_string(Clock::now().time_since_epoch().count()));
        Check(fs::create_directory(root), "fixture directory");
        Run(root,argv[1],(fs::absolute(argv[0]).parent_path()/"judas_meadow_copy").string());
        fs::remove_all(root);
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL " << e.what() << '\n';
        return 1;
    }
}
