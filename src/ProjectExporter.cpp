#include "WorldStreaming.h"
#include "Material.h"
#include "ModelArchive.h"
#include "AssetCook.h"
#include "Environment.h"
#include "NavigationAsset.h"
#include "terrain/TerrainNavigation.h"
#include "Deformable.h"
#include "AsyncFile.h"
#include "ProjectExporter.h"
#include "BuildIdentity.h"
#include "ToolProcess.h"
#include "modding/ModRuntime.h"
#include "AssetDependencies.h"
#include "terrain/TerrainAsset.h"
#include "../third_party/nlohmann/json.hpp"
#include "CollisionAsset.h"
#include "PhysicalMaterial.h"
#include "AppIcon.h"
#include "ScriptSystem.h"
#include "scripting/compiled/ModuleHost.h"
#include "AssetDatabase.h"
#include "EnginePaths.h"
#include "PlatformServices.h"
#include "GamePackage.h"
#include "Prefab.h"
#include "RuntimeUI.h"
#include "SceneFingerprint.h"
#include "SceneSerialization.h"
#include <chrono>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <set>
#include <stdexcept>

namespace fs = std::filesystem;
namespace {
void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}
bool Inside(const fs::path& path, const fs::path& root) {
    const auto relative = path.lexically_relative(root);
    return !relative.empty() && !relative.is_absolute() && *relative.begin() != "..";
}
void Copy(const fs::path& from, const fs::path& to) {
    fs::create_directories(to.parent_path());
    fs::copy_file(from, to, fs::copy_options::overwrite_existing);
}
// Query the executable itself, rather than trusting a possibly stale adjacent
// build file. No shell, renderer, application initialization or asset loading.
bool ReleaseRuntime(const fs::path& executable, nlohmann::json& identity, std::string& error) {
    std::string text;
    if (!CaptureToolOutput(executable, {"--build-info-json"}, text, error)) return false;
    if (!ValidateRuntimeBuildIdentity(text, error)) return false;
    identity = nlohmann::json::parse(text);
    return true;
}
void References(const Scene& scene, const AssetDatabase& assets, const ProjectClassification& categories,const ProjectNavigation& navigation) {
    const auto checkUI=[&](const SceneObject& o){if(!o.ui)return;auto* r=assets.Find(o.ui->asset);UIDocument d;std::string error;Require(r&&!r->missing&&r->type==AssetType::UI,"Missing UI document "+o.ui->asset);Require(LoadUIDocument(r->path,d,error)&&ValidateUIAssets(d,assets,error),"UI: "+error);};
    const auto check = [&](const AssetId& id, AssetType type) {
        if (id.empty()) return;
        const auto* record = assets.Find(id);
        Require(record && !record->missing && record->type == type,
                "Missing or wrong-type required " + std::string(AssetTypeName(type)) + " asset " + id);
    };
    const auto checkRender=[&](const SceneRenderComponent& render){
        check(render.meshAsset,AssetType::Mesh);check(render.shadowMeshAsset,AssetType::Mesh);check(render.textureAsset,AssetType::Texture);
        auto overrides=[&](const MaterialOverride& value){for(const auto& texture:value.textures)if(texture)check(*texture,AssetType::Texture);};
        overrides(render.instanceOverrides);
        for(const auto& slot:render.materials){check(slot.asset,AssetType::Material);overrides(slot.overrides);}
        for(const auto* bindings:{&render.sourceMaterials, &render.partMaterials,&render.runtimeMaterials})for(const auto& [_,slot]:*bindings){check(slot.asset,AssetType::Material);overrides(slot.overrides);}
    };
    check(scene.Settings().roomProbeAsset,AssetType::Environment);
    check(scene.Settings().secondRoom.roomProbeAsset,AssetType::Environment);
    check(scene.Settings().environmentAsset,AssetType::Environment);
    if(!scene.Settings().appearanceResetState.empty()){auto baseline=scene.Settings();std::string error;Require(DecodeAppearanceState(baseline.appearanceResetState,baseline,error),"Appearance baseline: "+error);check(baseline.environmentAsset,AssetType::Environment);}
    for (const auto& object : scene.Objects()) {
        if(object.audioZone)check(object.audioZone->asset,AssetType::AudioEffect);
        checkUI(object);
        check(object.prefabAsset, AssetType::Prefab);
        if (object.render) {
            checkRender(*object.render);
        }
        for(const auto& slot:object.scripts)check(slot.asset,AssetType::Script);
        if (object.audioEmitter) check(object.audioEmitter->asset, AssetType::Audio);
        if (object.particleEmitter) check(object.particleEmitter->textureAsset, AssetType::Texture);
    }
    Scene resolved; std::string error;
    Require(ResolvePrefabs(scene, &assets, resolved, error), "Prefab resolution: " + error);
    Require(ValidateSceneClassification(resolved,categories,error),"Classification: "+error);
    std::string scripts;
    if (!ScriptSystem::SourceFingerprint(assets, resolved, scripts, error))
        throw std::runtime_error("Scripts: " + error);
    // Overrides/source content must be validated too, not just placeholders.
    Scene flattened;Require(FlattenHierarchy(resolved,flattened,error),error);
    for (const auto& object : flattened.Objects()) {
        if (object.landscape) {
            check(object.landscape->asset, AssetType::Terrain);
            TerrainV2::Source source;
            const auto* record = assets.Find(object.landscape->asset);
            Require(TerrainV2::ValidateOwner(object, &assets, error) && record &&
                    TerrainV2::LoadAsset(record->path, source, error), "Landscape: " + error);
            if (object.navigationSurface && object.navigationSurface->enabled) {
                TerrainV2::NavigationInput input;
                input.settings = *object.navigationSurface;
                Require(navigation.profiles.count(input.settings.profile),
                        "Landscape navigation: unknown project agent profile");
                input.profile = navigation.profiles.at(input.settings.profile);
                const bool valid = TerrainV2::ValidateNavigationInput(input, error);
                Require(valid, "Landscape navigation: " + error);
            }
        }
        if(object.body){if(!object.body->physicalMaterial.empty()){check(object.body->physicalMaterial,AssetType::PhysicalMaterial);PhysicalMaterial material;auto* record=assets.Find(object.body->physicalMaterial);Require(record&&LoadPhysicalMaterial(record->path,material,error),"Physical material: "+error);}std::vector<std::string> ids;if(!object.body->collisionAsset.empty())ids.push_back(object.body->collisionAsset);for(auto& c:object.body->compoundBoxes)if(!c.assetId.empty())ids.push_back(c.assetId);for(auto& id:ids){check(id,AssetType::Collision);auto* record=assets.Find(id);CollisionAsset cooked;Require(record&&LoadCollisionAsset(record->path,cooked,error),"Collision: "+error);if(!cooked.sourceAsset.empty()){check(cooked.sourceAsset,AssetType::Mesh);auto* source=assets.Find(cooked.sourceAsset);Require(source&&!CollisionAssetStale(cooked,source->path,error),"Stale collision source/settings; recook "+cooked.sourceAsset+": "+error);}}}
        if(object.deformable){check(object.deformable->asset,AssetType::Deformable);auto* record=assets.Find(object.deformable->asset);std::vector<uint8_t> bytes;DeformableAsset deform;Require(record&&ReadWholeFile(record->path,bytes,error)&&DecodeDeformableAsset(bytes,deform,error),"Deformable: "+error);if(!deform.sourceAsset.empty()){auto* source=assets.Find(deform.sourceAsset);std::string fingerprint;Require(source&&SceneFingerprintSha256File(source->path,fingerprint,error)&&fingerprint==deform.sourceFingerprint,"Stale deformable source: "+deform.sourceAsset+"; rebake");}}
        if(object.navigationSurface && object.navigationSurface->enabled && !object.landscape){check(object.navigationSurface->asset,AssetType::Navigation);const auto* record=assets.Find(object.navigationSurface->asset);NavigationData data;NavigationGeometry geometry;Require(record&&LoadNavigation(record->path,data,error),"Navigation: "+error);Require(CollectNavigationGeometry(flattened,object,navigation,geometry,error,&assets)&&geometry.fingerprint==data.fingerprint,"Stale navigation bake: "+error);}
        checkUI(object);
        if(object.audioZone)check(object.audioZone->asset,AssetType::AudioEffect);
        if (object.render) {
            checkRender(*object.render);
        }
        for(const auto& slot:object.scripts)check(slot.asset,AssetType::Script);
        if (object.audioEmitter) check(object.audioEmitter->asset, AssetType::Audio);
        if (object.particleEmitter) check(object.particleEmitter->textureAsset, AssetType::Texture);
    }
}
}

bool ExportProject(const Project& project, const ProjectExportOptions& options,
                   ProjectExportResult& result, std::string& error) {
    const auto start = std::chrono::steady_clock::now();
    fs::path staging, backup;
    try {
        Require(project.IsLoaded(), "Open a project before exporting");
        ProjectSettings validated; std::string validationError;
        const bool settingsValid = Project::ParseFromString(Project::SerializeToString(project.Settings()), validated, validationError);
        Require(settingsValid, "Invalid project settings: " + validationError);
        Require(!options.destination.empty(), "Choose a package destination directory");
        if (options.stageContentOnly) {
#ifdef _WIN32
            throw std::runtime_error("Cross-target staging requires Linux export tools");
#endif
            Require(!options.runtimeExecutable.empty(),
                    "Cross-target staging requires a matching Release runtime and no desktop compilation");
            Require(!fs::exists(fs::symlink_status(options.destination)),
                    "Cross-target staging requires a fresh destination");
        }
        const auto root = fs::canonical(project.RootDir());
        const auto destination = fs::weakly_canonical(fs::absolute(options.destination));
        Require(!Inside(destination, root) && !Inside(root, destination) && destination != root,
                "Export destination must be outside the source project and must not contain it");
        const auto executable = fs::absolute(options.runtimeExecutable.empty()
            ? fs::u8path(EngineExecutableDir()) / RuntimeExecutableName() : fs::path(options.runtimeExecutable));
        nlohmann::json runtimeIdentity;
        std::string runtimeIdentityError;
        const auto verifyRuntime = [&](const fs::path &runtime) {
            const bool matches = fs::is_regular_file(runtime) &&
                ReleaseRuntime(runtime, runtimeIdentity, runtimeIdentityError);
            Require(matches, "A matching runnable Release judas executable is required: " + runtime.string() +
                    (runtimeIdentityError.empty() ? "" : ": " + runtimeIdentityError));
        };
        if (options.stageContentOnly)
            verifyRuntime(executable);
        else
            Require(options.runtimeExecutable.empty(), "Native script export cannot use a supplied executable");
        const auto engineRoot = options.engineDataRoot.empty()
            ? fs::path(ResolveEngineDataPath("assets/fonts/DejaVuSans.ttf")).parent_path().parent_path().parent_path()
            : fs::path(options.engineDataRoot);
        Require(fs::is_regular_file(engineRoot / "assets/fonts/DejaVuSans.ttf"), "Missing engine UI font");
        Require(fs::is_regular_file(engineRoot / "third_party/RUNTIME_NOTICES.txt"), "Missing runtime dependency license notices");
        AssetDatabase assets; assets.Scan(project.RootDir(), project.AssetsDir());
        JudasMods::Contract modContract;const bool hasModContract=!project.Settings().modContract.empty();
        if(hasModContract){Require(JudasMods::ParseContract(project.Settings().modContract,modContract,error),error);Require(modContract.registries==JudasMods::RegistryIdentity(project),"mod contract registry identity mismatch");}
        std::string iconPath;
        if (!project.Settings().iconAsset.empty()) {
            const auto* icon = assets.Find(project.Settings().iconAsset);
            Require(icon && !icon->missing && icon->type == AssetType::Texture,
                    "Missing project app icon " + project.Settings().iconAsset);
            iconPath = icon->path;
            Require(fs::path(iconPath).extension() == ".png", "Project app icon must be a PNG texture asset");
            const bool iconValid = ValidateAppIcon(iconPath, error);
            Require(iconValid, "Invalid project app icon: " + error);
        }
        Require(ValidateLocalizationAssets(project.Settings().localization,assets,error),"Localization: "+error);
        Require(assets.Problems().empty(), assets.Problems().empty() ? "" :
                "Asset database: " + assets.Problems().front().path + ": " + assets.Problems().front().message);
        // Share one verified registry across every scene and prefab. The package
        // compiler still reads exactly the bytes inside the final staging tree.
        JudasCompiled::ModuleHost::Lease scripts;
        if (!JudasCompiled::ModuleHost::Acquire(assets, scripts, error))
            throw std::runtime_error("Scripts: " + error);
        std::set<fs::path> scenes;
        Require(!project.Settings().startupScene.empty(), "Project has no startup scene");
        const auto startup = fs::absolute(project.StartupScenePath()).lexically_normal();
        Require(fs::canonical(startup) == startup, "Startup scene must use its real project-relative path, not a symlink alias");
        scenes.insert(startup);
        if (fs::exists(project.ScenesDir())) {
            for (const auto& entry : fs::recursive_directory_iterator(project.ScenesDir()))
                if (entry.is_regular_file() && entry.path().extension() == ".judas") {
                    Require(fs::canonical(entry.path()) == fs::absolute(entry.path()).lexically_normal(), "Scene symlink aliases are not exportable: " + entry.path().string());
                    scenes.insert(fs::canonical(entry.path()));
                }
        }
        const auto registeredScenes=scenes;
        if(!project.Settings().exportScenes.empty()){
            scenes.clear();for(const auto& name:project.Settings().exportScenes){auto path=(root/name).lexically_normal();Require(registeredScenes.count(path),"Included scene is not registered: "+name);scenes.insert(path);}
        }
        for(const auto& name:project.Settings().excludeScenes){auto path=(root/name).lexically_normal();Require(registeredScenes.count(path),"Excluded scene is not registered: "+name);scenes.erase(path);}
        if(hasModContract&&modContract.enabled){for(auto& [_,r]:modContract.published)if(r.kind=="scene")Require(scenes.count(fs::path(project.Resolve(r.value))),"published mod scene is excluded/missing: "+r.value);for(auto& [_,r]:modContract.replacements)if(r.target.kind=="scene")Require(scenes.count(fs::path(project.Resolve(r.target.value))),"replacement mod scene is excluded/missing: "+r.target.value);}
        Require(scenes.count(startup),"Startup scene is excluded from export");
        const auto safeContentPath = [&](const fs::path& relative) {
            Require(!relative.empty() && !relative.is_absolute() && Inside((root / relative).lexically_normal(), root), "Unsafe package content path: " + relative.string());
            const auto first = relative.begin()->string();
#ifdef _WIN32
            std::string windowsFirst = first;
            std::transform(windowsFirst.begin(), windowsFirst.end(), windowsFirst.begin(), [](unsigned char c){ return char(std::tolower(c)); });
            Require(windowsFirst != "judas.exe" && windowsFirst != "engine" &&
                    windowsFirst != "game.judasproj" && windowsFirst != "runtime_requirements.txt" &&
                    windowsFirst != "game-icon.png" && windowsFirst != "dependencies.json" && windowsFirst != "build_provenance.json" &&
                    windowsFirst != kGamePackageMarker && fs::path(windowsFirst).extension() != ".dll",
                    "Project content collides with Windows package path: " + relative.string());
#endif
            Require(first != "engine" && first != "judas" && first != "game.judasproj" &&
                    first != kGamePackageMarker && first != "RUNTIME_REQUIREMENTS.txt" && first != "game-icon.png" && first != "DEPENDENCIES.json" && first != "BUILD_PROVENANCE.json",
                    "Project content collides with reserved package path: " + relative.string());
        };
        safeContentPath(project.Settings().assetsDir);
        safeContentPath(project.Settings().scenesDir);
        std::map<AssetId,std::set<std::string>> included;
        std::set<std::string> auxiliary;
        auto include=[&](const AssetId& id,const std::string& reason){if(id.empty())return;auto* r=assets.Find(id);Require(r&&!r->missing,"Missing required asset "+id+" ("+reason+")");included[id].insert(reason);};
        if(project.Settings().exportAssetPolicy=="all")for(const auto& [id,_]:assets.Records())include(id,"conservative registered asset policy");
        if(hasModContract&&modContract.enabled){for(auto& [_,r]:modContract.published)if(r.kind!="scene")include(r.value,"published mod contract reference");for(auto& [_,r]:modContract.replacements)if(r.target.kind!="scene")include(r.target.value,"explicit mod replacement target");}
        for(const auto& id:project.Settings().runtimeAssets)include(id,"explicit runtime/save root");
        for(const auto& id:project.Settings().startupUIAssets){
            const auto* asset=assets.Find(id);
            Require(asset&&!asset->missing&&(asset->type==AssetType::Texture||asset->type==AssetType::Font),
                    "Startup UI requires a registered texture or font: "+id);
            include(id,"required startup UI resource");
        }
        include(project.Settings().iconAsset,"project icon");include(project.Settings().worldManifest,"composed world manifest");
        for(const auto& id:project.Settings().localization.fonts)include(id,"project localization");
        for(const auto& [_,locale]:project.Settings().localization.locales){include(locale.catalog,"project localization");for(const auto& id:locale.fonts)include(id,"project localization");}
        // Existing save identity hashes these registered sets conservatively.
        // Preserve the content contract; no schema/fingerprint change to prune them.
        for(const auto& [id,r]:assets.Records())if(r.type==AssetType::Script||r.type==AssetType::UI||r.type==AssetType::Font||r.type==AssetType::Catalog)include(id,"dynamic script/UI or save fingerprint compatibility");
        for (const auto& path : scenes) {
            safeContentPath(path.lexically_relative(root));
            Require(Inside(path, root), "Scene escapes project root: " + path.string());
            Scene scene; std::string detail;
            const bool loaded = LoadSceneFromFile(path.string(), scene, detail);
            Require(loaded, "Invalid scene " + path.string() + ": " + detail);
            References(scene, assets, project.Settings().classification,project.Settings().navigation);
            std::set<AssetId> references;CollectSceneAssetReferences(scene,references);for(const auto& id:references)include(id,"scene "+path.lexically_relative(root).generic_string());
        }
        if(!project.Settings().worldManifest.empty()){
            auto* record=assets.Find(project.Settings().worldManifest);WorldManifest manifest;std::string detail;
            Require(record&&record->type==AssetType::World,"Missing world manifest asset");
            Require(LoadWorldManifest(record->path,manifest,detail)&&ValidateWorldManifest(manifest,project,detail),detail);
            std::map<std::string,PreparedWorldRegion> products;
            for (const auto& [id, region] : manifest.regions) {
                Require(scenes.count((root / region.scene).lexically_normal()),
                        "World manifest requires excluded scene: " + region.scene);
                // Read detail only after preparation has written the diagnostic.
                const bool ready = PrepareWorldRegion(region, project, assets, products[id], detail);
                Require(ready, "World region: " + detail);
            }
            Require(ValidateWorldQualifiedReferences(manifest,products,detail),detail);
        }
        // Visit each identity once, handle cycles/shared roots, and retain all
        // dependencies of dynamically requested prefabs just like scene content.
        // Bind the bytes used for dependency discovery to the later staged
        // payload. A changing source must not publish an inconsistent package.
        std::map<AssetId,std::string> hashes;
        std::set<AssetId> pending;
        for (const auto& [id,_] : included) pending.insert(id);
        while (!pending.empty()) {
            const auto id = *pending.begin();
            pending.erase(pending.begin());
            const auto& record = *assets.Find(id);
            safeContentPath(record.relativePath);
            Require(Inside(fs::canonical(record.path), root), "Asset escapes project root: " + record.relativePath);
            std::string detail;
            const bool hashed = SceneFingerprintSha256File(record.path, hashes[id], detail);
            Require(hashed, detail);
            std::set<AssetId> deps;
            const bool collected = CollectAssetDependencies(record, deps, auxiliary, detail);
            Require(collected, "Dependency " + id + ": " + detail);
            for (const auto& dep : deps) {
                include(dep, "dependency of " + id);
                if (!dep.empty() && !hashes.count(dep)) pending.insert(dep);
            }
        }
        for(const auto& path:auxiliary){Require(fs::is_regular_file(path)&&Inside(fs::canonical(path),root),"Missing/unsafe model dependency: "+path);safeContentPath(fs::path(path).lexically_relative(root));}
        for (const auto& [id, record] : assets.Records()) {
            if(!included.count(id))continue;
            std::string detail;
            const bool valid = AssetDatabase::ValidateAssetFile(record.path, record.type, detail);
            Require(valid, "Invalid asset " + record.relativePath + ": " + detail);
            if(record.type==AssetType::Mesh&&fs::path(record.path).extension()==".judasmodel") {
                const bool fresh=VerifyImportedModelFresh(root.string(),record.path,detail);
                Require(fresh,"Imported model: "+detail);
            }
            if(record.type==AssetType::Material){MaterialDefinition m;Require(LoadMaterial(record.path,m,detail),detail);for(auto& map:m.maps)if(!map.asset.empty()){auto* texture=assets.Find(map.asset);Require(texture&&!texture->missing&&texture->type==AssetType::Texture,"Missing material texture "+map.asset);}}
            if(record.type==AssetType::UI){UIDocument d;Require(LoadUIDocument(record.path,d,detail)&&ValidateUIAssets(d,assets,detail),"UI dependency: "+detail);}
            if (record.type == AssetType::Prefab) {
                Scene prefab; Require(LoadSceneFromFile(record.path, prefab, detail), detail);
                References(prefab, assets, project.Settings().classification,project.Settings().navigation);
            }
        }
        fs::create_directories(destination.parent_path());
        if (fs::exists(destination)) {
            Require(!options.stageContentOnly, "Cross-target staging requires a fresh destination");
            GamePackage old; std::string detail;
            Require(fs::is_directory(destination) && ReadGamePackage(destination.string(), old, detail),
                    "Refusing to replace a directory that is not a Judas package: " + destination.string());
        }
        // Unique sibling directory, no deletion of guessed temporary names.
        staging = fs::u8path(CreateExportStagingDirectory(destination.parent_path()));
#ifdef _WIN32
        const auto libraries = executable.parent_path() / "windows-runtime";
        Require(fs::is_directory(libraries), "Windows runtime library directory missing; build the Windows SDK first");
        std::ifstream manifest(libraries / "required-dlls.txt");
        Require(bool(manifest), "Windows runtime DLL manifest missing; rebuild the Windows SDK");
        std::string required; size_t libraryCount = 0;
        while (std::getline(manifest, required)) {
            if (!required.empty() && required.back() == '\r') required.pop_back();
            Require(!required.empty() && fs::path(required).filename() == required && fs::path(required).extension() == ".dll",
                    "Invalid Windows runtime DLL manifest entry");
            Require(fs::is_regular_file(libraries / required), "Missing Windows runtime library: " + required);
            Copy(libraries / required, staging / required); ++libraryCount;
        }
        Require(libraryCount >= 3 && manifest.eof(), "Incomplete Windows runtime DLL manifest");
        const auto licenses = executable.parent_path() / "windows-licenses";
        Require(fs::is_regular_file(licenses / "SDL2.txt") && fs::is_regular_file(licenses / "GLM.txt"),
                "Windows dependency licenses missing; rebuild the Windows SDK");
        for(const auto& entry:fs::directory_iterator(licenses))
            if(entry.is_regular_file()) Copy(entry.path(), staging / "engine/licenses" / entry.path().filename());

#endif
        if (iconPath.empty()) {
            const bool iconWritten = WriteDefaultAppIcon((staging / "game-icon.png").string(), error);
            Require(iconWritten, error);
        } else Copy(iconPath, staging / "game-icon.png");
        fs::create_directories(staging / project.Settings().assetsDir);
        fs::create_directories(staging / project.Settings().scenesDir);
        for (const auto& path : scenes) Copy(path, staging / path.lexically_relative(root));
        nlohmann::json report={{"version",1},{"policy",project.Settings().exportAssetPolicy},{"included",nlohmann::json::array()},{"excluded",nlohmann::json::array()},{"scenes",nlohmann::json::array()},{"auxiliary",auxiliary},{"assetBytes",0},{"deduplicatedBytes",0}};
        std::map<std::string,fs::path> payloads;uintmax_t assetBytes=0,deduplicated=0,excluded=0;
        for(const auto& path:scenes)report["scenes"].push_back(path.lexically_relative(root).generic_string());
        report["auxiliary"]=nlohmann::json::array();for(const auto& path:auxiliary){Copy(path,staging/fs::path(path).lexically_relative(root));report["auxiliary"].push_back(fs::path(path).lexically_relative(root).generic_string());}
        for (const auto& [id, record] : assets.Records()) {
            if(!included.count(id)){auto bytes=fs::file_size(record.path);std::string hash,detail;const bool hashed=SceneFingerprintSha256File(record.path,hash,detail);Require(hashed,detail);excluded+=bytes;report["excluded"].push_back({{"id",id},{"path",record.relativePath},{"type",AssetTypeName(record.type)},{"sha256",hash},{"bytes",bytes}});continue;}
            if(fs::path(record.path).extension()==".judasmesh"||fs::path(record.path).extension()==".judastex"){std::string freshness;Require(CookedAssetFresh(record.path,freshness),freshness);}
            const auto relative = fs::path(record.relativePath);
            Require(!relative.is_absolute() && Inside((root / relative).lexically_normal(), root), "Unsafe asset path");
            const auto key=std::string(AssetTypeName(record.type))+":"+hashes.at(id);auto old=payloads.find(key);bool shared=false;
            if(old!=payloads.end()){fs::create_directories((staging/relative).parent_path());std::error_code ec;fs::create_hard_link(old->second,staging/relative,ec);shared=!ec;}
            if(!shared)Copy(record.path,staging/relative);
            // A hard link reuses a payload checked on its first copy. In that
            // case check the logical alias itself, which we did not copy.
            std::string stagedHash, hashError;
            const auto checked = shared ? fs::path(record.path) : staging/relative;
            const bool hashed = SceneFingerprintSha256File(checked.string(), stagedHash, hashError);
            Require(hashed, hashError);
            Require(stagedHash == hashes.at(id), "Asset changed during export: " + record.relativePath);
            const auto bytes = fs::file_size(staging/relative);
            assetBytes += bytes;
            if (shared) deduplicated += bytes;
            payloads.emplace(key,staging/relative);
            report["included"].push_back({{"id",id},{"path",record.relativePath},{"type",AssetTypeName(record.type)},{"bytes",bytes},{"sha256",hashes.at(id)},{"reasons",included.at(id)},{"sharedPayload",shared}});
            std::string detail;
            Require(AssetDatabase::WriteMeta((staging / relative).string() + kAssetMetaExtension,
                    id, record.type, relative.generic_string(), detail), detail);
        }
        const auto write = [&](const fs::path& path, const std::string& text) {
            std::ofstream file(staging / path, std::ios::binary); file << text;
            Require(static_cast<bool>(file), "Cannot write " + path.string());
        };
        // Preserve co-located asset redistribution notices without copying
        // arbitrary development files. Only ancestors of registered assets.
        std::set<fs::path> notices;
        for (const auto& [id, record] : assets.Records()) {
            if(!included.count(id))continue;
            for (auto directory = fs::path(record.path).parent_path(); Inside(directory, root); directory = directory.parent_path())
                for (const char* name : {"LICENSE", "LICENSE.txt", "LICENSE.md", "COPYING"})
                    if (fs::is_regular_file(directory / name)) notices.insert(directory / name);
        }
        for (const auto& notice : notices) {
            const auto relative = notice.lexically_relative(root); safeContentPath(relative);
            Copy(notice, staging / relative);
        }
        report["assetBytes"]=assetBytes;report["deduplicatedBytes"]=deduplicated;report["excludedAssetBytes"]=excluded;report["physicalAssetBytes"]=assetBytes-deduplicated;
        write("DEPENDENCIES.json",report.dump(2)+"\n");
        auto packagedSettings=project.Settings();
        packagedSettings.saveIdentity=project.Settings().saveIdentity.empty()?SceneFingerprintSha256(project.Settings().name+"\n"+fs::path(project.ProjectFile()).filename().string()):project.Settings().saveIdentity;
        write("game.judasproj", Project::SerializeToString(packagedSettings));
        if (!options.stageContentOnly) {
            // Compile the exact bytes that will ship. An editor save while the
            // compiler runs cannot mix new sources into the previous game unit.
            const auto compiled = staging / RuntimeExecutableName();
            std::string output, failure;
            const bool built = CaptureToolOutput(fs::path(EngineExecutableDir()) / "judas_compile_game",
                {(staging / "game.judasproj").string(), compiled.string()}, output, failure, std::chrono::minutes(20), 65536);
            Require(built, "Native script export failed: " + (output.empty() ? failure : output));
            verifyRuntime(compiled);
#ifndef _WIN32
            fs::permissions(staging / "judas", fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec, fs::perm_options::add);
#endif
            std::string runtimeHash;
            const bool runtimeFingerprinted = SceneFingerprintSha256File(
                (staging / RuntimeExecutableName()).string(), runtimeHash, error);
            Require(runtimeFingerprinted,
                    "Cannot fingerprint packaged runtime: " + error);
            write("BUILD_PROVENANCE.json", nlohmann::json{{"schema", 1},
                {"exporter", nlohmann::json::parse(BuildIdentityJson())},
                {"runtime", runtimeIdentity}, {"runtime_sha256", runtimeHash}}.dump(2) + "\n");
        }
        // Stable across moves/re-exports/settings edits. Equal project names AND
        // source project filenames share a legacy fallback namespace; explicit authored
        // identities distinguish new projects. Strict scene digest
        // still rejects incompatible authored baselines. Not an absolute path.
        const auto saveId = packagedSettings.saveIdentity;
        write(kGamePackageMarker, "JudasPackage 1\nproject \"game.judasproj\"\nsave-id \"" + saveId + "\"\n");
        // Engine presentation is package-relative, just like its font. Older
        // hand-built fixture roots can use the functional text loading fallback.
        const auto splash=engineRoot / "assets/branding/judas-startup.jsplash";
        if(fs::is_regular_file(splash))Copy(splash,staging / "engine/assets/branding/judas-startup.jsplash");
        Copy(engineRoot / "assets/fonts/DejaVuSans.ttf", staging / "engine/assets/fonts/DejaVuSans.ttf");
        Copy(engineRoot / "assets/fonts/DejaVuSans-LICENSE.txt", staging / "engine/licenses/DejaVuSans.txt");
        Copy(engineRoot / "third_party/RUNTIME_NOTICES.txt", staging / "engine/third_party/RUNTIME_NOTICES.txt");
        const auto vulkanNotices = engineRoot / "third_party/vulkan";
        if (!options.stageContentOnly && runtimeIdentity.value("vulkan", false) && fs::is_regular_file(vulkanNotices / "PROVENANCE.json")) {
            // Recursive fs::copy applies the SDK's directory modes before
            // copying children. A system installation may be read-only.
            const auto destination = staging / "engine/third_party/vulkan";
            for (const auto& entry : fs::recursive_directory_iterator(vulkanNotices)) {
                const auto target = destination / entry.path().lexically_relative(vulkanNotices);
                const auto status = entry.symlink_status();
                if (fs::is_directory(status)) fs::create_directories(target);
                else {
                    Require(fs::is_regular_file(status), "Invalid Vulkan notice: " + entry.path().string());
                    Copy(entry.path(), target);
                }
            }
        }
        Copy(engineRoot / "LICENSE", staging / "engine/licenses/Judas.txt");
#ifdef _WIN32
        write("RUNTIME_REQUIREMENTS.txt", "Judas Windows x64 Release package — UNVALIDATED candidate. Run judas.exe.\nRequires Windows 10/11 x64 and an OpenGL 3.3 graphics driver.\nRequired non-system runtime DLLs are bundled according to this build's windows-runtime manifest. ICU and compiler-runtime linkage depend on the selected Windows toolchain; consult BUILD_PROVENANCE.json and engine/licenses. SDL2 is statically linked.\nNo editor, source tree or build directory is required. Saves use LocalAppData/judas/games/<save-id>/Saves.\nAsset policy/inclusion: DEPENDENCIES.json. Licenses: engine/licenses and engine/third_party/RUNTIME_NOTICES.txt.\n");
#else
        const auto graphicsRequirements = runtimeIdentity.value("vulkan", false)
            ? "Requires the system Vulkan loader (libvulkan.so.1). Default graphics: OpenGL 3.3 or later. "
              "Set JUDAS_GRAPHICS=vulkan to select a Vulkan 1.3 or later driver.\n"
            : "Requires an OpenGL 3.3 or later graphics driver.\n";
        if (!options.stageContentOnly) write("RUNTIME_REQUIREMENTS.txt",
              std::string("Judas Linux desktop Release package. Run ./judas (no arguments).\n"
                          "Requires compatible glibc/libstdc++, SDL2 and its system dependencies.\n") +
              graphicsRequirements +
              "No editor or development tree is required. Platform libraries are system provided; not bundled.\n"
              "Unicode text libraries and ICU locale/boundary data are statically linked.\n"
              "Project fonts/catalogs are packaged assets; no desktop font or ICU_DATA lookup.\n"
              "Asset policy and inclusion reasons: DEPENDENCIES.json. All is conservative; closure requires explicit dynamic/runtime roots. Scenes follow project inclusion/exclusion policy.\n"
              "Saves: $XDG_DATA_HOME/judas/games/<save-id>/Saves, otherwise $HOME/.local/share/...\n"
              "Third-party notices: engine/third_party/RUNTIME_NOTICES.txt and engine/licenses.\n");
#endif
        ProjectExportResult completed; completed.packageDirectory = destination.string();
        if (scripts && project.Settings().saveMode == "world")
            completed.restoreWarnings = scripts->restoreWarnings;
        completed.assetCount = included.size();completed.assetBytes=assetBytes;completed.deduplicatedBytes=deduplicated;completed.excludedAssetBytes=excluded; completed.sceneCount = scenes.size();
        for (const auto& entry : fs::recursive_directory_iterator(staging))
            if (entry.is_regular_file()) completed.bytes += entry.file_size();
        if (fs::exists(destination)) {
            Require(!options.stageContentOnly, "Cross-target staging requires a fresh destination");
            backup = staging.string() + "-previous";
            fs::rename(destination, backup);
        }
        try { fs::rename(staging, destination); }
        catch (...) { if (!backup.empty()) fs::rename(backup, destination); throw; }
        staging.clear();
        // A cleanup error does not undo a successfully promoted complete game.
        std::error_code cleanup;
        if (!backup.empty()) fs::remove_all(backup, cleanup);
        completed.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        result = completed;
        error.clear(); return true;
    } catch (const std::exception& exception) {
        std::error_code cleanup;
        if (!staging.empty()) fs::remove_all(staging, cleanup);
        error = "Export failed: " + std::string(exception.what()); return false;
    }
}

bool ValidateSceneContent(const Scene& scene,const AssetDatabase& assets,const ProjectClassification& classification,const ProjectNavigation& navigation,std::string& error){try{References(scene,assets,classification,navigation);error.clear();return true;}catch(const std::exception& e){error=e.what();return false;}}
