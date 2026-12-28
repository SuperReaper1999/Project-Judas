#include "AssetBrowserModel.h"
#include "SceneFingerprint.h"
#include "AssetBrowserPanel.h"
#include <algorithm>
#include <filesystem>
#include <set>

namespace {
std::string SafeRelative(std::filesystem::path value) {
    value = value.lexically_normal();
    if (value.is_absolute())
        return {};
    for (const auto &part : value)
        if (part == "..")
            return {};
    const auto text = value.generic_string();
    return text == "." ? std::string{} : text;
}
} // namespace
std::string EditorAssetBrowserPath(const AssetRecord &record, const std::string &assetsDirectory) {
    namespace fs = std::filesystem;
    if (!record.owner.empty()) {
        auto owner = record.owner;
        std::replace(owner.begin(), owner.end(), '/', '_');
        std::replace(owner.begin(), owner.end(), '\\', '_');
        auto relative = SafeRelative(fs::path(record.relativePath));
        if (relative.empty())
            relative = fs::path(record.path).filename().generic_string();
        return "Mods/" + owner + "/" + relative;
    }
    auto path = SafeRelative(fs::path(record.path).lexically_relative(fs::path(assetsDirectory)));
    if (!path.empty())
        return path;
    // A malformed or out-of-tree record can still be inspected without becoming
    // a navigation escape or masquerading as a writable assets-relative path.
    return "External/" + record.id + "/" + fs::path(record.path).filename().generic_string();
}
std::vector<std::string> EditorAssetBrowserDirectories(const AssetDatabase &assets) {
    std::set<std::string> directories{std::string{}};
    for (const auto &[id, record] : assets.Records()) {
        (void)id;
        auto parent = std::filesystem::path(EditorAssetBrowserPath(record, assets.AssetsDir())).parent_path();
        while (!parent.empty()) {
            directories.insert(parent.generic_string());
            parent = parent.parent_path();
        }
    }
    return {directories.begin(), directories.end()};
}
bool EditorAssetBrowserContains(const std::string &path, const std::string &directory, bool recursive) {
    const auto parent = std::filesystem::path(path).parent_path().generic_string();
    if (parent == directory)
        return true;
    if (!recursive)
        return false;
    return directory.empty() ||
           (parent.size() > directory.size() && parent.compare(0, directory.size(), directory) == 0 &&
            parent[directory.size()] == '/');
}
std::vector<const AssetRecord *> EditorAssetBrowserRecords(const AssetDatabase &assets,
                                                           const std::string &directory, bool recursive,
                                                           int type, bool missingOnly) {
    std::vector<const AssetRecord *> records;
    for (const auto &[id, record] : assets.Records()) {
        (void)id;
        if (type >= 0 && int(record.type) != type)
            continue;
        if (missingOnly && !record.missing)
            continue;
        if (EditorAssetBrowserContains(EditorAssetBrowserPath(record, assets.AssetsDir()), directory,
                                       recursive))
            records.push_back(&record);
    }
    std::sort(records.begin(), records.end(), [](const auto *a, const auto *b) {
        const auto left = std::filesystem::path(a->relativePath).filename().generic_string();
        const auto right = std::filesystem::path(b->relativePath).filename().generic_string();
        return left != right                        ? left < right
               : a->relativePath != b->relativePath ? a->relativePath < b->relativePath
                                                    : a->id < b->id;
    });
    return records;
}

bool EditorCanAssignAsset(const AssetRecord *record, AssetType type) {
    return record && !record->missing && record->type == type;
}

bool EditorCopySharedMaterial(AssetDatabase &db, const AssetId &id, AssetRecord &copy, std::string &error) {
    const auto *source = db.Find(id);
    if (!EditorCanAssignAsset(source, AssetType::Material)) {
        error = "Choose a registered, available material first.";
        return false;
    }
    namespace fs = std::filesystem;
    const auto stem = fs::path(source->path).stem().string();
    for (unsigned i = 1; i <= 1000; ++i) {
        const auto dest = fs::path("materials") / (stem + "-local-" + std::to_string(i) + ".judasmat");
        const auto path = fs::path(db.AssetsDir()) / dest;
        std::error_code ec;
        if (fs::exists(path, ec) || ec || fs::exists(path.string() + kAssetMetaExtension, ec) || ec)
            continue;
        return db.Import(source->path, dest.generic_string(), copy, error);
    }
    error = "No free material copy name. Check the project materials directory.";
    return false;
}


void EditorMaterialDraft::Record(const std::string &before, unsigned active) {
    if (before != SerializeMaterial(value)) {
        if (!active || active != gesture) {
            if (undo.size() == 32) undo.erase(undo.begin());
            undo.push_back(before);
        }
        redo.clear();
        ++revision;
        gesture = active;
    }
    if (active != gesture) gesture = 0;
}

void EditorMaterialDraft::Navigate(bool forward) {
    auto &from = forward ? redo : undo;
    auto &to = forward ? undo : redo;
    MaterialDefinition next;
    if (from.empty() || !ParseMaterial(from.back(), next, error)) return;
    to.push_back(SerializeMaterial(value));
    from.pop_back();
    value = std::move(next);
    gesture = 0;
    ++revision;
}

bool EditorMaterialDraft::Load(const AssetRecord &record) {
    error.clear();
    MaterialDefinition loaded;
    if (!EditorCanAssignAsset(&record, AssetType::Material)) {
        error = "Material unavailable.";
        return false;
    }
    std::string bytes, meta;
    if (!SceneFingerprintSha256File(record.path,bytes,error) ||
        !SceneFingerprintSha256File(record.path+kAssetMetaExtension,meta,error) ||
        !LoadMaterial(record.path, loaded, error)) return false;
    sourceHash=bytes;
    metadataHash=meta;
    undo.clear();
    redo.clear();
    gesture = 0;
    ++revision;
    id = record.id;
    value = std::move(loaded);
    saved = SerializeMaterial(value);
    return true;
}

bool EditorMaterialDraft::Publish(const AssetRecord &record, const AssetDatabase &db) {
    error.clear();
    if (id != record.id || record.readOnly || db.Find(record.id) != &record || saved.empty() ||
        !EditorCanAssignAsset(&record, AssetType::Material)) {
        error = "The material is unavailable or read-only.";
        return false;
    }
    MaterialDefinition live;
    if (!LoadMaterial(record.path, live, error)) return false;
    if (SerializeMaterial(live) != saved) {
        error = "Source changed. Draft retained. Reload to discard your edits.";
        return false;
    }
    for (const auto &map : value.maps) {
        if (!map.asset.empty() && !EditorCanAssignAsset(db.Find(map.asset), AssetType::Texture)) {
            error = "Missing or invalid texture: " + map.asset;
            return false;
        }
    }
    namespace fs = std::filesystem;
    const auto stage = record.path + ".draft-" + MintAssetId();
    struct Cleanup {
        std::string path;
        ~Cleanup() { std::error_code ec; fs::remove(path,ec); }
    } cleanup{stage};
    std::string bytes, meta, next;
    if (!SaveMaterial(stage,value,error) || !SceneFingerprintSha256File(stage,next,error) ||
        next!=SceneFingerprintSha256(SerializeMaterial(value))) {
        error="Cannot stage the complete material. Draft retained.";
        return false;
    }
    std::error_code ec;
    if (!SceneFingerprintSha256File(record.path,bytes,error) || bytes!=sourceHash ||
        !SceneFingerprintSha256File(record.path+kAssetMetaExtension,meta,error) || meta!=metadataHash ||
        fs::is_symlink(record.path,ec) || ec) {
        error="Material or metadata changed. Reload before saving.";
        return false;
    }
    fs::rename(stage,record.path,ec);
    if (ec) { error="Cannot replace material. Draft retained."; return false; }
    sourceHash=next;
    saved = SerializeMaterial(value);
    return true;
}
