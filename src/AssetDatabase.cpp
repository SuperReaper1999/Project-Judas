#include "WorldStreaming.h"
#include "../third_party/nlohmann/json.hpp"
#include "AudioEnvironment.h"
#include "NavigationAsset.h"
#include "AssetDatabase.h"
#include "terrain/TerrainAsset.h"
#include "CollisionAsset.h"
#include "PhysicalMaterial.h"
#include "SpriteAnimation.h"
#include "Material.h"
#include "Environment.h"
#include "Prefab.h"
#include "SceneSerialization.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#if defined(__linux__) && !defined(__ANDROID__)
#include <fcntl.h>
#endif

#include "MeshData.h"
#include "AudioData.h"
#include "ModelLoader.h"
#include "TextureData.h"
#include "TextureLoader.h"
#include "RuntimeUI.h"
#include "Localization.h"

namespace fs = std::filesystem;

namespace {
std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string Quote(const std::string& s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out + "\"";
}
bool Tokenize(const std::string& line, std::vector<std::pair<std::string, bool>>& out, std::string& error) {
    out.clear();
    std::size_t i = 0;
    while (i < line.size()) {
        const char c = line[i];
        if (c == ' ' || c == '\t' || c == '\r') { ++i; continue; }
        if (c == '#') break;
        if (c == '"') {
            std::string text;
            ++i;
            bool closed = false;
            while (i < line.size()) {
                if (line[i] == '\\' && i + 1 < line.size()) { text += line[i + 1]; i += 2; continue; }
                if (line[i] == '"') { closed = true; ++i; break; }
                text += line[i++];
            }
            if (!closed) { error = "unterminated string"; return false; }
            out.emplace_back(text, true);
            continue;
        }
        std::string text;
        while (i < line.size() && line[i] != ' ' && line[i] != '\t' && line[i] != '\r' && line[i] != '#') text += line[i++];
        out.emplace_back(text, false);
    }
    return true;
}
std::string Generic(const fs::path& p) { return p.lexically_normal().generic_string(); }
bool IsInside(const fs::path& path, const fs::path& directory) {
    const fs::path relative = path.lexically_normal().lexically_relative(directory.lexically_normal());
    // Compare path components: Assets_backup is not inside Assets, while
    // a legitimate filename beginning with ".." is not a parent traversal.
    return !relative.empty() && relative != "." && !relative.is_absolute() && *relative.begin() != "..";
}
bool CanCreateMetadata(const std::string& metaPath, std::string& outError) {
    std::error_code ec;
    const fs::file_status status = fs::symlink_status(metaPath, ec);
    if (ec && status.type() != fs::file_type::not_found) {
        outError = "could not inspect asset metadata: " + metaPath + ": " + ec.message();
        return false;
    }
    if (fs::exists(status)) {
        // Missing assets and invalid sidecars still carry authored evidence;
        // importing/tracking another file must not silently replace them.
        outError = "asset metadata already exists: " + metaPath;
        return false;
    }
    return true;
}

// The editor queues IDs. Recheck their current owners when the request is
// executed. A hot reload can legitimately change the asset bytes under one ID.
bool AssetParentInside(const fs::path& path, const fs::path& root) {
    if (!IsInside(path, root)) return false;
    std::error_code ec;
    const auto resolvedRoot = fs::canonical(root, ec);
    if (ec) return false;
    const auto parent = fs::weakly_canonical(path.parent_path(), ec);
    return !ec && (parent == resolvedRoot || IsInside(parent, resolvedRoot));
}

bool ReadMetaFile(const std::string& metaPath, AssetId& outId, AssetType& outType, std::string& outSource,
                  std::string& outError, std::string* backup);

bool CurrentAssetPair(const AssetRecord& record, const std::string& root, std::string& error,
                      std::string* backup = nullptr) {
    const auto meta = record.path + kAssetMetaExtension;
    std::error_code ec;
    if (record.missing || !AssetParentInside(record.path, root) ||
        !fs::is_regular_file(fs::symlink_status(record.path, ec)) ||
        !fs::is_regular_file(fs::symlink_status(meta, ec))) {
        error = "expected an asset and its regular sidecar inside Assets. Rescan " + record.path;
        return false;
    }
    AssetId id;
    AssetType type;
    std::string source;
    if (!ReadMetaFile(meta, id, type, source, error, backup)) return false;
    if (id != record.id || type != record.type || source != record.source) {
        error = "asset metadata changed. Rescan before editing " + meta;
        return false;
    }
    return true;
}

// A destination can appear after preflight, including during rollback.
bool MoveExclusive(const fs::path& from, const fs::path& to, std::error_code& ec) {
#if defined(__linux__) && !defined(__ANDROID__)
    if (::renameat2(AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE) == 0) return true;
    ec = std::error_code(errno, std::generic_category());
#else
    fs::create_hard_link(from, to, ec);
    if (ec) return false;
    if (fs::remove(from, ec)) return true;
    std::error_code ignored;
    if (fs::equivalent(from, to, ignored)) fs::remove(to, ignored);
#endif
    return false;
}
}  // namespace

const char* AssetTypeName(AssetType type) {
    switch (type) {
        case AssetType::Terrain:return "terrain";
        case AssetType::Collision:return "collision";
        case AssetType::SpriteSheet:return "spriteSheet";
        case AssetType::PhysicalMaterial:return "physicalMaterial";
        case AssetType::Deformable:return "deformable";
        case AssetType::AudioEffect:return "audio-effect";
        case AssetType::Material:return "material";
        case AssetType::World: return "world";
        case AssetType::Catalog: return "catalog";
        case AssetType::Environment:return "environment";
        case AssetType::Mesh: return "mesh";
        case AssetType::Texture: return "texture";
        case AssetType::Font: return "font";
        case AssetType::Audio: return "audio";
        case AssetType::Prefab: return "prefab";
        case AssetType::Script: return "script";
        case AssetType::UI: return "ui";
        case AssetType::Navigation: return "navigation";
    }
    return "mesh";
}

bool AssetTypeForExtension(const std::string& extension, AssetType& outType) {
    const std::string e = Lower(extension);
    if(e==".judasterrain"){outType=AssetType::Terrain;return true;}
    if(e==".judassprite"){outType=AssetType::SpriteSheet;return true;}
    if(e==".judasphysmat"){outType=AssetType::PhysicalMaterial;return true;}
    if(e==".judascollision"){outType=AssetType::Collision;return true;}
    if(e==".judasdeform"){outType=AssetType::Deformable;return true;}
    if(e==".judasreverb"){outType=AssetType::AudioEffect;return true;}
    if(e==".judasmat"){outType=AssetType::Material;return true;}
    if(e==".judasworld"){outType=AssetType::World;return true;}
    if(e==".judasloc"){outType=AssetType::Catalog;return true;}
    if(e==".judasenv"){outType=AssetType::Environment;return true;}
    if(e==".judasnav"){outType=AssetType::Navigation;return true;}
    if(e==".judasui"){outType=AssetType::UI;return true;}
    if (e == ".js") { outType = AssetType::Script; return true; }
    if (e == ".judasprefab") { outType = AssetType::Prefab; return true; }
    if (e == ".judasmesh" || e == ".judasmodel" || e == ".obj" || e == ".gltf" || e == ".glb") { outType = AssetType::Mesh; return true; }
    if (e == ".judastex" || e == ".png" || e == ".jpg" || e == ".jpeg" || e == ".bmp" || e == ".tga") { outType = AssetType::Texture; return true; }
    if (e == ".wav" || e == ".mp3" || e == ".flac") { outType = AssetType::Audio; return true; }
    if (e == ".ttf" || e == ".otf") { outType = AssetType::Font; return true; }
    return false;
}

bool IsValidAssetId(const AssetId& id) {
    if (id.size() != 32) return false;
    for (char c : id) {
        if (!std::isxdigit(static_cast<unsigned char>(c)) || std::isupper(static_cast<unsigned char>(c))) return false;
    }
    return true;
}

AssetId MintAssetId() {
    static std::mt19937_64 generator(static_cast<unsigned long long>(
        std::chrono::high_resolution_clock::now().time_since_epoch().count()) ^ 0x9e3779b97f4a7c15ull);
    static const char* hex = "0123456789abcdef";
    AssetId id;
    for (int i = 0; i < 2; ++i) {
        unsigned long long v = generator();
        for (int n = 0; n < 16; ++n) {
            id += hex[v & 0xf];
            v >>= 4;
        }
    }
    return id;
}

bool AssetDatabase::ValidateAssetFile(const std::string& path, AssetType type, std::string& outError) {
    switch (type) {
        case AssetType::Terrain:{TerrainV2::Source source;return TerrainV2::LoadAsset(path,source,outError);}
        case AssetType::Material:{MaterialDefinition m;return LoadMaterial(path,m,outError);}
        case AssetType::World:{WorldManifest m;return LoadWorldManifest(path,m,outError);}
        case AssetType::Catalog:{Catalog d;return LoadCatalog(path,d,outError);}
        case AssetType::Environment:{EnvironmentData d;return LoadEnvironment(path,d,outError);}
        case AssetType::Mesh: {
            MeshData data;
            return LoadModelMesh(path, data, outError);
        }
        case AssetType::Texture: {
            TextureData data;
            return LoadTextureFromFile(path, data, outError);
        }
        case AssetType::SpriteSheet:{SpriteSheet sheet;return LoadSpriteSheet(path,sheet,outError);}
        case AssetType::PhysicalMaterial:{PhysicalMaterial m;return LoadPhysicalMaterial(path,m,outError);}
        case AssetType::Collision: {CollisionAsset a;return LoadCollisionAsset(path,a,outError);}
        case AssetType::Deformable: {std::ifstream s(path,std::ios::binary);std::vector<unsigned char> bytes{std::istreambuf_iterator<char>(s),{}};DeformableAsset a;return DecodeDeformableAsset(bytes,a,outError);}
        case AssetType::Navigation: {NavigationData d;return LoadNavigation(path,d,outError);}
        case AssetType::UI: {UIDocument d;return LoadUIDocument(path,d,outError);}
        case AssetType::Script: { std::ifstream input(path);if(!input){outError="Cannot read script";return false;}return true;}
        case AssetType::Prefab: { Scene scene; return LoadSceneFromFile(path,scene,outError) && ValidatePrefab(scene,outError); }
        case AssetType::Audio: return ValidateAudioFile(path,outError);
        case AssetType::AudioEffect:{AudioEnvironmentSettings d;return LoadAudioEnvironment(path,d,outError);}
        case AssetType::Font: { std::shared_ptr<const TextFont> f;return LoadTextFont(path,f,outError); }
    }
    return false;
}

bool AssetDatabase::WriteMeta(const std::string& metaPath, const AssetId& id, AssetType type, const std::string& source,
                              std::string& outError) {
    std::ofstream file(metaPath, std::ios::binary | std::ios::trunc);
    if (!file) { outError = "could not write asset metadata: " + metaPath; return false; }
    file << "JudasAssetMeta " << kAssetMetaFormatVersion << "\n";
    file << "id " << Quote(id) << "\n";
    file << "type " << AssetTypeName(type) << "\n";
    file << "source " << Quote(source) << "\n";
    return static_cast<bool>(file);
}

bool AssetDatabase::ReadMeta(const std::string& metaPath, AssetId& outId, AssetType& outType, std::string& outSource,
                             std::string& outError) {
    return ReadMetaFile(metaPath, outId, outType, outSource, outError, nullptr);
}

namespace {
bool ReadMetaFile(const std::string& metaPath, AssetId& outId, AssetType& outType, std::string& outSource,
                  std::string& outError, std::string* backup) {
    std::ifstream file(metaPath, std::ios::binary);
    if (!file) { outError = "could not open asset metadata: " + metaPath; return false; }
    std::string line;
    std::size_t lineNumber = 0;
    bool header = false, idSeen = false, typeSeen = false, sourceSeen = false;
    while (std::getline(file, line)) {
        // Rollback must use exactly the bytes we validated, including comments,
        // CRLF and a possibly unterminated final line.
        if (backup) {
            backup->append(line);
            if (!file.eof()) backup->push_back('\n');
        }
        ++lineNumber;
        std::vector<std::pair<std::string, bool>> tokens;
        std::string error;
        if (!Tokenize(line, tokens, error)) { outError = metaPath + ":" + std::to_string(lineNumber) + ": " + error; return false; }
        if (tokens.empty()) continue;
        const auto fail = [&](const std::string& m) { outError = metaPath + ":" + std::to_string(lineNumber) + ": " + m; return false; };
        if (!header) {
            if (tokens.size() != 2 || tokens[0].first != "JudasAssetMeta") return fail("expected 'JudasAssetMeta <version>'");
            if (tokens[1].first != std::to_string(kAssetMetaFormatVersion)) return fail("unsupported metadata version " + tokens[1].first);
            header = true;
            continue;
        }
        if (tokens.size() != 2) return fail("expected 'key value'");
        const std::string& key = tokens[0].first;
        if (key == "id") {
            if (idSeen) return fail("duplicate id");
            if (!tokens[1].second || !IsValidAssetId(tokens[1].first)) return fail("id must be a quoted 32-hex-digit string");
            outId = tokens[1].first;
            idSeen = true;
        } else if (key == "type") {
            if (typeSeen) return fail("duplicate type");
            if(tokens[1].first=="terrain")outType=AssetType::Terrain;
            else if(tokens[1].first=="audio-effect")outType=AssetType::AudioEffect;
            else if(tokens[1].first=="material")outType=AssetType::Material;
            else if(tokens[1].first=="world")outType=AssetType::World;
            else if(tokens[1].first=="catalog")outType=AssetType::Catalog;
            else if(tokens[1].first=="environment")outType=AssetType::Environment;
            else if (tokens[1].first == "mesh") outType = AssetType::Mesh;
            else if (tokens[1].first == "texture") outType = AssetType::Texture;
            else if (tokens[1].first == "font") outType = AssetType::Font;
            else if (tokens[1].first == "audio") outType = AssetType::Audio;
            else if (tokens[1].first == "script") outType = AssetType::Script;
            else if(tokens[1].first=="spriteSheet")outType=AssetType::SpriteSheet;
            else if(tokens[1].first=="physicalMaterial")outType=AssetType::PhysicalMaterial;
            else if(tokens[1].first=="collision")outType=AssetType::Collision;
            else if(tokens[1].first=="deformable")outType=AssetType::Deformable;
            else if(tokens[1].first=="navigation")outType=AssetType::Navigation;
            else if(tokens[1].first=="ui")outType=AssetType::UI;
            else if (tokens[1].first == "prefab") outType = AssetType::Prefab;
            else return fail("type must be mesh, texture, font, audio or prefab");
            typeSeen = true;
        } else if (key == "source") {
            if (sourceSeen) return fail("duplicate source");
            if (!tokens[1].second) return fail("source must be a quoted string");
            outSource = tokens[1].first;
            sourceSeen = true;
        } else {
            return fail("unknown key '" + key + "'");
        }
    }
    if (file.bad()) { outError = "could not read asset metadata: " + metaPath; return false; }
    if (!header) { outError = metaPath + ": empty or missing header"; return false; }
    if (!idSeen || !typeSeen || !sourceSeen) { outError = metaPath + ": missing id, type or source"; return false; }
    return true;
}
}  // namespace

std::shared_ptr<const AssetDatabase::DependencyPaths> AssetDatabase::CapturePaths(AssetType type) const {
    if (!m_directories) return std::make_shared<DependencyPaths>(); // moved from
    std::lock_guard lock(m_directories->mutex);
    auto& paths = type == AssetType::Texture ? m_directories->textures : m_directories->meshes;
    if (!paths) {
        auto snapshot = std::make_shared<DependencyPaths>();
        for (const auto& [id, record] : m_records)
            if (record.type == type && !record.missing)
                snapshot->emplace_hint(snapshot->end(), id, record.path);
        paths = std::move(snapshot);
    }
    return paths;
}

std::shared_ptr<const AssetDatabase::DependencyPaths> AssetDatabase::CaptureTexturePaths() const {
    return CapturePaths(AssetType::Texture);
}

std::shared_ptr<const AssetDatabase::DependencyPaths> AssetDatabase::CaptureMeshPaths() const {
    return CapturePaths(AssetType::Mesh);
}

void AssetDatabase::Scan(const std::string& projectRoot, const std::string& assetsDir) {
    m_modCatalog.clear();m_modImports.clear();m_identityQualifier={};
    m_projectRoot = Generic(fs::absolute(projectRoot));
    m_assetsDir = Generic(fs::absolute(assetsDir));
    InvalidateDirectories();
    m_records.clear();
    m_untracked.clear();
    m_problems.clear();
    std::error_code ec;
    if (!fs::is_directory(m_assetsDir, ec)) {
        m_problems.push_back({m_assetsDir, "assets directory does not exist"});
        return;
    }
    std::vector<fs::path> metas, files;
    for (const auto& entry : fs::recursive_directory_iterator(m_assetsDir, ec)) {
        if (!entry.is_regular_file()) continue;
        if (entry.path().extension() == kAssetMetaExtension) metas.push_back(entry.path());
        else files.push_back(entry.path());
    }
    std::sort(metas.begin(), metas.end());
    std::sort(files.begin(), files.end());
    std::map<std::string, bool> tracked;
    for (const fs::path& meta : metas) {
        AssetRecord record;
        std::string error;
        if (!ReadMeta(Generic(meta), record.id, record.type, record.source, error)) {
            m_problems.push_back({Generic(meta), error});
            continue;
        }
        const fs::path assetPath = meta.parent_path() / meta.stem();  // strip .judasmeta
        record.path = Generic(assetPath);
        record.relativePath = Generic(fs::path(record.path).lexically_relative(m_projectRoot));
        record.missing = !fs::is_regular_file(assetPath, ec);
        if (record.missing) m_problems.push_back({Generic(meta), "asset file is missing: " + record.path});
        const auto existing = m_records.find(record.id);
        if (existing != m_records.end()) {
            m_problems.push_back({Generic(meta), "duplicate asset id " + record.id + " (also " + existing->second.path + ")"});
            continue;
        }
        m_records[record.id] = record;
        tracked[record.path] = true;
    }
    for (const fs::path& file : files) {
        AssetType type;
        if (!AssetTypeForExtension(file.extension().string(), type)) continue;
        if (!tracked.count(Generic(file))) m_untracked.push_back(Generic(file));
    }
}

const AssetRecord* AssetDatabase::Find(const AssetId& id) const {
    const auto it = m_records.find(id);
    return it == m_records.end() ? nullptr : &it->second;
}

const AssetRecord* AssetDatabase::FindByRelativePath(const std::string& relativePath) const {
    for (const auto& [id, record] : m_records) {
        if (record.relativePath == relativePath) return &record;
    }
    return nullptr;
}

bool AssetDatabase::Track(const std::string& assetPath, AssetRecord& outRecord, std::string& outError, const AssetId& forcedId) {
    std::error_code ec;
    const fs::path absolute = fs::absolute(assetPath, ec).lexically_normal();
    if (!fs::is_regular_file(absolute, ec)) { outError = "asset file does not exist: " + assetPath; return false; }
    if (!IsInside(absolute, m_assetsDir)) { outError = "asset is not inside the assets directory: " + assetPath; return false; }
    const std::string metaPath = Generic(absolute) + kAssetMetaExtension;
    if (!CanCreateMetadata(metaPath, outError)) return false;
    AssetType type;
    if (!AssetTypeForExtension(absolute.extension().string(), type)) {
        outError = "unsupported asset type: " + absolute.extension().string();
        return false;
    }
    if (!ValidateAssetFile(Generic(absolute), type, outError)) return false;
    const auto local=MintAssetId();
    AssetId id;try{id=forcedId.empty()?(m_identityQualifier?m_identityQualifier(local):local):forcedId;}catch(const std::exception& e){outError=e.what();return false;}
    if (!IsValidAssetId(id)) { outError = "invalid asset id"; return false; }
    if (m_records.count(id)) { outError = "asset id already in use: " + id; return false; }
    if (!WriteMeta(metaPath, id, type, Generic(absolute), outError)) return false;
    AssetRecord record;
    record.id = id;
    record.type = type;
    record.path = Generic(absolute);
    record.relativePath = Generic(absolute.lexically_relative(m_projectRoot));
    record.source = record.path;
    InvalidateDirectories();
    m_records[id] = record;
    m_untracked.erase(std::remove(m_untracked.begin(), m_untracked.end(), record.path), m_untracked.end());
    outRecord = record;
    return true;
}

bool AssetDatabase::Import(const std::string& sourcePath, const std::string& destinationRelative, AssetRecord& outRecord,
                           std::string& outError) {
    std::error_code ec;
    const fs::path source = fs::absolute(sourcePath, ec).lexically_normal();
    if (!fs::is_regular_file(source, ec)) { outError = "source file does not exist: " + sourcePath; return false; }
    AssetType type;
    if (!AssetTypeForExtension(source.extension().string(), type)) {
        outError = "unsupported asset type '" + source.extension().string() + "' (supported: .obj, .png/.jpg/.bmp/.tga, .ttf, .wav/.mp3/.flac)";
        return false;
    }
    if (!ValidateAssetFile(Generic(source), type, outError)) return false;
    fs::path destination = fs::path(m_assetsDir) / (destinationRelative.empty() ? source.filename().string() : destinationRelative);
    if (fs::is_directory(destination, ec)) destination /= source.filename();
    destination = destination.lexically_normal();
    if (!IsInside(destination, m_assetsDir)) { outError = "destination must be inside the assets directory"; return false; }
    if (fs::exists(destination, ec)) { outError = "destination already exists: " + Generic(destination); return false; }
    const std::string metaPath = Generic(destination) + kAssetMetaExtension;
    if (!CanCreateMetadata(metaPath, outError)) return false;
    AssetId id;try{const auto local=MintAssetId();id=m_identityQualifier?m_identityQualifier(local):local;}catch(const std::exception& e){outError=e.what();return false;}
    if(!IsValidAssetId(id)||m_records.count(id)){outError="invalid/duplicate imported asset identity";return false;}
    fs::create_directories(destination.parent_path(), ec);
    fs::copy_file(source, destination, ec);
    if (ec) { outError = "could not copy asset into the project: " + ec.message(); return false; }
    AssetRecord record;
    if (!WriteMeta(metaPath, id, type, Generic(source), outError)) {
        fs::remove(destination, ec);
        return false;
    }
    record.id = id;
    record.type = type;
    record.path = Generic(destination);
    record.relativePath = Generic(destination.lexically_relative(m_projectRoot));
    record.source = Generic(source);
    InvalidateDirectories();
    m_records[id] = record;
    outRecord = record;
    return true;
}

bool AssetDatabase::Move(const AssetId& id, const std::string& newRelative, std::string& outError) {
    if(auto* record=Find(id);record&&record->readOnly){outError="published base/mod content is read-only; fork owned content first";return false;}
    const auto it = m_records.find(id);
    if (it == m_records.end()) { outError = "unknown asset id " + id; return false; }
    AssetRecord& record = it->second;
    std::error_code ec;
    fs::path destination = (fs::path(m_assetsDir) / newRelative).lexically_normal();
    if (!AssetParentInside(destination, m_assetsDir)) { outError = "destination must be inside the assets directory"; return false; }
    if (destination.extension() != fs::path(record.path).extension()) { outError = "moving an asset must keep its file extension"; return false; }
    if (fs::exists(fs::symlink_status(destination, ec))) { outError = "destination already exists: " + Generic(destination); return false; }
    const std::string metaPath = Generic(destination) + kAssetMetaExtension;
    if (!CanCreateMetadata(metaPath, outError) || !CurrentAssetPair(record, m_assetsDir, outError)) return false;
    fs::create_directories(destination.parent_path(), ec);
    if (ec || !MoveExclusive(record.path, destination, ec)) {
        outError = "could not move asset: " + ec.message();
        return false;
    }
    if (!MoveExclusive(record.path + kAssetMetaExtension, metaPath, ec)) {
        outError = "could not move asset metadata: " + ec.message();
        if (!MoveExclusive(destination, record.path, ec))
            outError += ". Could not restore asset from " + Generic(destination) + ": " + ec.message();
        return false;
    }
    InvalidateDirectories();
    record.path = Generic(destination);
    record.relativePath = Generic(destination.lexically_relative(m_projectRoot));
    return true;
}

bool AssetDatabase::Remove(const AssetId& id, std::string& outError) {
    if(auto* record=Find(id);record&&record->readOnly){outError="published base/mod content is read-only; fork owned content first";return false;}
    const auto it = m_records.find(id);
    if (it == m_records.end()) { outError = "unknown asset id " + id; return false; }
    const auto& record = it->second;
    std::string backup;
    if (!CurrentAssetPair(record, m_assetsDir, outError, &backup)) return false;
    const auto meta = record.path + kAssetMetaExtension;
    // Remove the small, recoverable sidecar first. Preserve the original
    // bytes (including comments), and never overwrite a concurrent replacement.
    std::error_code ec;
    if (!fs::remove(meta, ec)) {
        outError = "could not remove asset metadata: " + meta + (ec ? ": " + ec.message() : "");
        return false;
    }
    if (!fs::remove(record.path, ec)) {
        outError = "could not remove asset: " + record.path + (ec ? ": " + ec.message() : "");
        auto* file = std::fopen(meta.c_str(), "wbx");
        const bool written = file && std::fwrite(backup.data(), 1, backup.size(), file) == backup.size();
        if (!file || std::fclose(file) != 0 || !written)
            outError += ". Could not restore metadata: " + meta;
        return false;
    }
    InvalidateDirectories();
    m_records.erase(it);
    return true;
}

bool AssetDatabase::SetEffectiveRecords(std::map<AssetId,AssetRecord> records,std::string catalog,std::map<std::string,std::set<std::string>> imports,std::string& error){
 std::map<std::string,const AssetRecord*> paths;
 for(const auto& [id,r]:records){
  if(id!=r.id||!IsValidAssetId(id)||r.missing||r.path.empty()){error="invalid effective asset record";return false;}
  auto [previous,inserted]=paths.emplace(r.relativePath,&r);
  if(!inserted){const auto& other=*previous->second;if(other.owner!=r.owner||other.path!=r.path||other.type!=r.type){error="ambiguous effective asset path: "+r.relativePath;return false;}}
 }
 // Replacement aliases can share provider paths; FindByRelativePath must identify
 // the owned module rather than whichever logical replacement key sorts first.
    InvalidateDirectories();
 m_records=std::move(records);m_modCatalog=std::move(catalog);m_modImports=std::move(imports);error.clear();return true;
}
bool AssetDatabase::ModuleImportAllowed(const std::string& from,const std::string& to)const{
 if(m_modCatalog.empty())return true;
 auto* a=FindByRelativePath(from);auto* b=FindByRelativePath(to);if(!a||!b)return false;
 if(a->owner==b->owner)return true;
 if(a->owner.empty())return false;
 auto i=m_modImports.find(a->owner);return i!=m_modImports.end()&&i->second.count(to)>0;
}
std::string AssetDatabase::PublishedModule(const std::string& from,const std::string& spec)const{
 if(spec.rfind("mod:",0)!=0||m_modCatalog.empty())return {};
 auto slash=spec.find('/',4);if(slash==std::string::npos)return {};
 try{
  auto catalog=nlohmann::json::parse(m_modCatalog);
  const auto& reference=catalog.at("exports").at(spec.substr(4,slash-4)).at(spec.substr(slash+1));
  if(reference.at("kind")!="script")return {};
  auto* record=Find(reference.at("value").get<std::string>());
  return record&&ModuleImportAllowed(from,record->relativePath)?record->relativePath:std::string();
 }catch(const std::exception&){return {};}
}
