#include "AssetDatabase.h"
#include "ResourceManager.h"
#include "RuntimeWorld.h"
#include "SceneFingerprint.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;
namespace {
constexpr const char* kIdA = "11111111111111111111111111111111";
constexpr const char* kIdB = "22222222222222222222222222222222";
constexpr const char* kMesh = "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
int checks = 0, failures = 0, cases = 0;
void Check(bool condition, const std::string& description) {
    ++checks;
    if (!condition) ++failures;
    std::cout << (condition ? "PASS " : "FAIL ") << description << '\n';
}
void Write(const fs::path& path, const std::string& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out << bytes;
    if (!out) throw std::runtime_error("fixture write failed: " + path.string());
}
std::string Read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("fixture read failed: " + path.string());
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
std::map<std::string, std::string> Files(const fs::path& root) {
    std::map<std::string, std::string> result;
    for (const auto& entry : fs::recursive_directory_iterator(root)) {
        const auto relative = entry.path().lexically_relative(root).generic_string();
        if (entry.is_symlink()) result.emplace(relative, "symlink: " + fs::read_symlink(entry.path()).generic_string());
        else if (entry.is_regular_file()) result.emplace(relative, Read(entry.path()));
    }
    return result;
}
std::string Records(const AssetDatabase& db) {
    std::ostringstream out;
    for (const auto& [id, r] : db.Records())
        out << id << '\n' << static_cast<int>(r.type) << '\n' << r.path << '\n' << r.relativePath << '\n'
            << r.source << '\n' << r.missing << '\n';
    for (const auto& p : db.Untracked()) out << "untracked " << p << '\n';
    for (const auto& p : db.Problems()) out << "problem " << p.path << ' ' << p.message << '\n';
    return out.str();
}
struct Fixture {
    fs::path root, assets, source;
    AssetDatabase db;
    explicit Fixture(const fs::path& base, const std::string& name)
        : root(base / name), assets(root / "Assets"), source(root / "external" / "source.obj") {
        ++cases;
        fs::create_directories(assets);
        Write(source, kMesh);
        Scan();
    }
    void Scan() { db.Scan(root.string(), assets.string()); }
    AssetRecord Tracked() {
        const fs::path path = assets / "original.obj";
        Write(path, kMesh);
        AssetRecord r;
        std::string error;
        if (!db.Track(path.string(), r, error, kIdA)) throw std::runtime_error("fixture Track failed: " + error);
        return r;
    }
    void Sidecar(const fs::path& asset, bool valid) {
        if (valid) {
            std::string error;
            if (!AssetDatabase::WriteMeta(asset.string() + kAssetMetaExtension, kIdB, AssetType::Mesh, "retained provenance", error))
                throw std::runtime_error(error);
        } else Write(asset.string() + kAssetMetaExtension, "JudasAssetMeta 1\nid broken\n# preserve these bytes\n");
    }
    template<class Operation> void Refusal(const std::string& label, Operation operation) {
        const auto beforeFiles = Files(root);
        const std::string beforeRecords = Records(db);
        std::string error;
        const bool accepted = operation(error);
        std::cout << "OBSERVATION " << label << " accepted=" << accepted << " error=" << error << '\n';
        Check(!accepted, label + ": request refused");
        Check(!error.empty(), label + ": useful refusal error");
        Check(Files(root) == beforeFiles, label + ": every existing file/sidecar byte preserved and no new files");
        Check(Records(db) == beforeRecords, label + ": database identity and diagnostics unchanged");
    }
};
void AppearanceIdentity(const fs::path& base) {
    Fixture f(base, "appearance");
    const AssetType types[] = {AssetType::Mesh, AssetType::Material, AssetType::Texture,
                               AssetType::Environment, AssetType::Font};
    std::map<AssetId, AssetRecord> records;
    std::string content = "Judas.MaterialSources.1";
    for (int i = 0; i < 5; ++i) {
        const auto id = std::string(32, char('1' + i));
        auto& record = records[id];
        record.id = id;
        record.type = types[i];
        record.relativePath = "source" + std::to_string(i);
        record.path = (f.assets / record.relativePath).string();
        // An unused asset can still be assigned by a script. Include an
        // empty file and a binary file crossing the streaming hash boundary.
        const auto bytes = i == 0 ? std::string(65537, '\0') : std::string(i - 1, 'b');
        Write(record.path, bytes);
        if (record.type != AssetType::Font) content += id + SceneFingerprintSha256(bytes);
    }
    std::string error, sceneHash;
    Scene scene;
    if (!f.db.SetEffectiveRecords(records, "", {}, error) ||
        !ComputeSceneFingerprint(scene, sceneHash, error))
        throw std::runtime_error("appearance fixture setup failed: " + error);
    const auto expected = SceneFingerprintSha256("Judas.ScriptedRuntime.1:" +
                          SceneFingerprintSha256(sceneHash + content));
    JobSystem pool(3);
    ResourceManager serial(nullptr, &f.db), parallel(nullptr, &f.db, &pool);
    RuntimeWorld world;
    auto matches = [&](ResourceManager& resources) {
        return world.Build(scene, &resources, error) && world.BaselineFingerprint() == expected;
    };
    Check(matches(serial), "serial build preserves the authored appearance digest");
    Check(matches(parallel), "worker build preserves the same asset-ID order");
    unsigned progress = 0;
    world.SetPreparationYield([&] { ++progress; });
    Check(matches(parallel) && progress == records.size() + 1,
          "preparation still yields once per catalog entry after its first callback");
    world.SetPreparationYield({});
    const auto& first = records.at(kIdA);
    const auto stamp = fs::last_write_time(first.path);
    Write(first.path, std::string(65537, 'x'));
    fs::last_write_time(first.path, stamp);
    Check(world.Build(scene, &parallel, error) && world.BaselineFingerprint() != expected,
          "same-size appearance edit with restored timestamp changes the save identity");
    const auto previous = world.BaselineFingerprint();
    fs::remove(records.at(kIdB).path);
    fs::remove(first.path);
    Check(!world.Build(scene, &parallel, error) && error == "cannot read appearance asset source0" &&
          world.IsBuilt() && world.BaselineFingerprint() == previous,
          "first failed asset in catalog order leaves the current world intact");
}
void DependencySnapshots(const fs::path& base) {
    Fixture f(base, "snapshots");
    auto empty = f.db.CaptureMeshPaths();
    auto mesh = f.Tracked();
    auto first = f.db.CaptureMeshPaths();
    Check(first == f.db.CaptureMeshPaths() && empty->empty() && first->at(kIdA) == mesh.path,
          "mesh tracking publishes one immutable directory per revision");
    auto copy = f.db;
    std::string error;
    Check(f.db.Move(kIdA, "renamed.obj", error) && copy.CaptureMeshPaths() == first &&
          f.db.CaptureMeshPaths()->at(kIdA) != first->at(kIdA), "rename leaves earlier readers intact");
    AssetRecord imported;
    Check(f.db.Import(f.source.string(), "new.obj", imported, error) &&
          f.db.CaptureMeshPaths()->size() == 2, "import updates mesh sources");
    Check(f.db.Remove(kIdA, error) && !f.db.CaptureMeshPaths()->count(kIdA), "remove retires mesh source");
    fs::remove(imported.path);
    f.Scan();
    Check(f.db.CaptureMeshPaths()->empty(), "missing file excluded after rescan");

    // The worker must continue to see the directory captured at admission,
    // even when the same database object is replaced before dependency lookup.
    Fixture g(base, "snapshot-worker");
    Write(g.assets / "map.png", "P6\n1 1\n255\nRGB");
    Write(g.assets / "test.judasmat", std::string("JudasMaterial 1\nmap 0 \"") +
          kIdA + "\" 10497 10497 9987 9729\n");
    if (!g.db.Track((g.assets / "map.png").string(), mesh, error, kIdA) ||
        !g.db.Track((g.assets / "test.judasmat").string(), mesh, error, kIdB))
        throw std::runtime_error(error);
    auto records = g.db.Records();
    records.erase(kIdA);
    std::weak_ptr<const AssetDatabase::DependencyPaths> original = g.db.CaptureTexturePaths();
    std::promise<void> entered, resume;
    auto paused = entered.get_future(), gate = resume.get_future();
    JobSystem jobs(1);
    ResourceManager manager(nullptr, &g.db, &jobs);
    manager.SetHeadlessResidency(true);
    manager.SetTrace([&](const ResourceTraceEvent& e) {
        if (e.point == ResourceTracePoint::FileReadEnd && e.asset == kIdB) {
            entered.set_value();
            gate.wait_for(std::chrono::seconds(10));
        }
    });
    manager.RequestMaterial(kIdB);
    Check(paused.wait_for(std::chrono::seconds(5)) == std::future_status::ready, "material worker paused");
    manager.SetTrace({});
    Check(g.db.SetEffectiveRecords(records, "overlay", {}, error) &&
          g.db.CaptureTexturePaths()->empty() && !original.expired(), "overlay leaves worker directory alive");
    resume.set_value();
    manager.WaitForAll();
    Check(manager.StateOf(kIdB) == ResourceState::Ready && original.expired(),
          "old material completes and releases its directory");
    manager.Invalidate(kIdB);
    manager.RequestMaterial(kIdB);
    manager.WaitForAll();
    Check(manager.ErrorOf(kIdB) == std::string("missing/wrong-type material texture ") + kIdA,
          "fresh generation sees exact missing texture error");
    manager.Invalidate(kIdB);
    manager.RequestMaterial(kIdB);
    manager.Invalidate(kIdB);
    g.Scan();
    manager.RequestMaterial(kIdB);
    manager.WaitForAll();
    Check(manager.StateOf(kIdB) == ResourceState::Ready, "cancelled generation cannot replace rescanned material");

    // Three jobs can finish without publication. The fourth binding is still
    // queued with the same dependency snapshot when the source changes.
    const AssetId shared[] = {kIdB, std::string(32,'3'), std::string(32,'4'), std::string(32,'5')};
    for (unsigned i=1; i<4; ++i) {
        const auto path = g.assets / ("shared"+std::to_string(i)+".judasmat");
        fs::copy_file(g.assets / "test.judasmat", path);
        if (!g.db.Track(path.string(), mesh, error, shared[i])) throw std::runtime_error(error);
    }
    manager.Invalidate(kIdB);
    for (const auto& id : shared) manager.RequestMaterial(id);
    jobs.WaitAll();
    Write(g.assets / "map.png", std::string(fs::file_size(g.assets / "map.png"), 'X'));
    manager.WaitForAll();
    Check(manager.StateOf(shared[0]) == ResourceState::Ready && manager.StateOf(shared[1]) == ResourceState::Ready &&
          manager.StateOf(shared[2]) == ResourceState::Ready && manager.StateOf(shared[3]) == ResourceState::Failed &&
          manager.Stats().preparedBytes == 0, "shared texture still reads and rejects same-size corrupt replacement");
}

void QueuedAssetEdits(const fs::path& base) {
    for (const std::string change : {"replacement", "missing", "folder", "symlink", "missing_meta",
                                     "corrupt_meta", "linked_meta", "changed_type", "changed_source"}) {
        Fixture f(base, "queued_" + change);
        const auto original = f.Tracked();
        const auto meta = original.path + kAssetMetaExtension;
        const auto directory = f.db.CaptureMeshPaths();
        std::string error;
        if (change == "replacement") {
            Write(original.path, std::string(kMesh) + "# newly imported object\n");
            f.Sidecar(original.path, true);
        } else if (change == "missing" || change == "folder" || change == "symlink") {
            fs::rename(original.path, f.root / "backup.obj");
            if (change == "folder") Write(fs::path(original.path) / "still_here", "keep");
            if (change == "symlink") fs::create_symlink(f.source, original.path);
        } else if (change == "missing_meta") {
            fs::remove(meta);
        } else if (change == "corrupt_meta") {
            f.Sidecar(original.path, false);
        } else if (change == "linked_meta") {
            fs::rename(meta, f.root / "backup.meta");
            fs::create_symlink(f.root / "backup.meta", meta);
        } else if (!AssetDatabase::WriteMeta(meta, kIdA, change == "changed_type" ? AssetType::Texture : AssetType::Mesh,
                                            change == "changed_source" ? "other" : original.source, error)) {
            throw std::runtime_error(error);
        }
        f.Refusal("Queued move " + change, [&](std::string& reason) {
            return f.db.Move(original.id, "nested/new.obj", reason);
        });
        f.Refusal("Queued removal " + change, [&](std::string& reason) {
            return f.db.Remove(original.id, reason);
        });
        Check(f.db.CaptureMeshPaths() == directory && !fs::exists(f.assets / "nested"),
              change + ": rejected edits preserve catalogue generation and directory layout");
        if (change == "replacement") {
            f.Scan();
            Check(!f.db.Find(kIdA) && f.db.Find(kIdB) && f.db.Find(kIdB)->path == original.path,
                  "Rescan publishes only the replacement ID");
        }
    }
    Fixture f(base, "queued_live");
    const auto original = f.Tracked();
    fs::create_symlink(f.root / "missing", f.assets / "occupied.obj");
    fs::create_directory_symlink(f.source.parent_path(), f.assets / "escape");
    for (const std::string path : {"occupied.obj", "escape/out.obj"})
        f.Refusal("Move refuses " + path, [&](std::string& reason) { return f.db.Move(kIdA, path, reason); });
    const auto edited = std::string(kMesh) + "# hot reload, same ID\n";
    Write(original.path, edited);
    const auto moved = f.assets / "fresh.obj";
    std::string error;
    Check(f.db.Move(kIdA, "fresh.obj", error) && Read(moved) == edited, "Same-ID hot reload survives move");
    f.Scan();
    Check(f.db.Remove(kIdA, error) && !f.db.Find(kIdA) && !fs::exists(moved) &&
          !fs::exists(moved.string() + kAssetMetaExtension), "Removal after rescan retires both files and ID");
}

void Run(const fs::path& base) {
    QueuedAssetEdits(base);
    DependencySnapshots(base);
    AppearanceIdentity(base);
    for (bool absolute : {false, true}) {
        Fixture f(base, absolute ? "import_absolute_escape" : "import_relative_escape");
        const std::string target = absolute ? (f.root / "Assets_backup" / "escaped.obj").string() : "../Assets_backup/escaped.obj";
        AssetRecord output;
        f.Refusal(absolute ? "Import absolute sibling-prefix escape" : "Import normalized sibling-prefix escape",
                  [&](std::string& error) { return f.db.Import(f.source.string(), target, output, error); });
    }
    for (bool absolute : {false, true}) {
        Fixture f(base, absolute ? "move_absolute_escape" : "move_relative_escape");
        const AssetRecord original = f.Tracked();
        const std::string target = absolute ? (f.root / "Assets_backup" / "escaped.obj").string() : "../Assets_backup/escaped.obj";
        f.Refusal(absolute ? "Move absolute sibling-prefix escape" : "Move normalized sibling-prefix escape",
                  [&](std::string& error) { return f.db.Move(original.id, target, error); });
    }
    for (bool valid : {false, true}) {
        Fixture f(base, valid ? "import_valid_orphan" : "import_corrupt_orphan");
        f.Sidecar(f.assets / "orphan.obj", valid);
        f.Scan();
        AssetRecord output;
        f.Refusal(valid ? "Import over missing-asset identity" : "Import over corrupt orphan sidecar",
                  [&](std::string& error) { return f.db.Import(f.source.string(), "orphan.obj", output, error); });
    }
    for (bool valid : {false, true}) {
        Fixture f(base, valid ? "move_valid_orphan" : "move_corrupt_orphan");
        const AssetRecord original = f.Tracked();
        f.Sidecar(f.assets / "orphan.obj", valid);
        f.Scan();
        f.Refusal(valid ? "Move over missing-asset identity" : "Move over corrupt orphan sidecar",
                  [&](std::string& error) { return f.db.Move(original.id, "orphan.obj", error); });
    }
    {
        Fixture f(base, "track_existing_identity");
        const AssetRecord original = f.Tracked();
        AssetRecord output;
        f.Refusal("Track existing identity with fresh forced ID",
                  [&](std::string& error) { return f.db.Track(original.path, output, error, kIdB); });
    }
    {
        Fixture f(base, "track_corrupt_sidecar");
        const fs::path asset = f.assets / "broken.obj";
        Write(asset, kMesh);
        f.Sidecar(asset, false);
        f.Scan();
        AssetRecord output;
        f.Refusal("Track existing corrupt sidecar",
                  [&](std::string& error) { return f.db.Track(asset.string(), output, error, kIdA); });
    }
    for (const std::string operation : {"Track", "Import", "Move"}) {
        Fixture f(base, "dangling_meta_" + operation);
        const fs::path destination = f.assets / "target.obj";
        AssetRecord original, output;
        if (operation == "Move") original = f.Tracked();
        if (operation == "Track") Write(destination, kMesh);
        fs::create_symlink(f.root / "missing-metadata-target", destination.string() + kAssetMetaExtension);
        f.Refusal(operation + " preserves dangling metadata symlink", [&](std::string& error) {
            if (operation == "Track") return f.db.Track(destination.string(), output, error, kIdB);
            if (operation == "Import") return f.db.Import(f.source.string(), "target.obj", output, error);
            return f.db.Move(original.id, "target.obj", error);
        });
    }
    {
        Fixture f(base, "track_outside");
        const fs::path outside = f.root / "Assets_backup" / "external.obj";
        Write(outside, kMesh);
        AssetRecord output;
        f.Refusal("Track sibling directory asset",
                  [&](std::string& error) { return f.db.Track(outside.string(), output, error, kIdA); });
    }
    {
        Fixture f(base, "track_dotdot_filename");
        const fs::path asset = f.assets / "..legitimate.obj";
        Write(asset, kMesh);
        AssetRecord output;
        std::string error;
        const bool ok = f.db.Track(asset.string(), output, error, kIdA);
        Check(ok, "Track accepts a file component beginning with two dots inside assets");
        Check(ok && output.path == asset.string() && output.id == kIdA, "Track records exact inside file identity");
    }
    {
        Fixture f(base, "normalized_inside_paths");
        AssetRecord imported;
        std::string error;
        const bool importedOk = f.db.Import(f.source.string(), "unused/../imported.obj", imported, error);
        Check(importedOk, "Import normalized path within assets");
        if (importedOk) {
            const auto oldMeta = Read(imported.path + kAssetMetaExtension);
            const bool moved = f.db.Move(imported.id, "models/../models/renamed.obj", error);
            Check(moved, "Move normalized path within assets");
            if (moved) {
                const auto* current = f.db.Find(imported.id);
                Check(current && current->relativePath == "Assets/models/renamed.obj", "Move preserves referenced ID and resolves new path");
                Check(current && Read(current->path + kAssetMetaExtension) == oldMeta, "Move keeps metadata byte-for-byte");
                f.Scan();
                current = f.db.Find(imported.id);
                Check(current && !current->missing && Read(current->path) == kMesh, "Rescan resolves same ID to moved decoded asset");
            }
        }
    }
    {
        Fixture f(base, "duplicate_metadata");
        const AssetRecord original = f.Tracked();
        const fs::path duplicate = f.assets / "z_duplicate.obj";
        Write(duplicate, kMesh);
        Write(duplicate.string() + kAssetMetaExtension, Read(original.path + kAssetMetaExtension));
        const auto before = Files(f.root);
        f.Scan();
        Check(f.db.Records().size() == 1 && f.db.Find(original.id) && f.db.Find(original.id)->path == original.path,
              "Duplicate metadata keeps deterministic first holder");
        bool reported = false;
        for (const auto& problem : f.db.Problems()) if (problem.message.find("duplicate asset id") != std::string::npos) reported = true;
        Check(reported, "Duplicate metadata reported explicitly");
        Check(Files(f.root) == before, "Duplicate scan preserves every file byte");
    }
}
} // namespace

int main() {
    const fs::path base = fs::temp_directory_path() / ("judas_asset_integrity_" +
        std::to_string(std::chrono::high_resolution_clock::now().time_since_epoch().count()));
    try {
        Run(base);
    } catch (const std::exception& error) {
        Check(false, std::string("unexpected exception: ") + error.what());
    }
    std::error_code error;
    fs::remove_all(base, error);
    Check(!error, "temporary fixtures removed");
    std::cout << "Asset integrity: " << cases << " cases, " << checks << " checks, " << failures << " failures\n";
    return failures == 0 ? 0 : 1;
}
