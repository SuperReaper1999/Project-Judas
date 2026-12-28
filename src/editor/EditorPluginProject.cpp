#include "EditorPluginSelection.h"
#include "EditorBakeJob.h"
#include "EditorPluginScript.h"
#include <fstream>
#include "EditorPluginComponents.h"
#include "AssetBrowserPanel.h"
#include "EditorDocument.h"
#include "EditorPanels.h"
#include "ProjectSettingsHistory.h"
#include "SceneFingerprint.h"
#include <algorithm>
#include <filesystem>
#include <fcntl.h>
#include <cstdio>

namespace {
namespace fs = std::filesystem;

bool ValidId(const char (&value)[33]) {
    return !value[32] && (!value[0] || IsValidAssetId(value));
}

// Stage outside the scanned library. One exclusive directory rename makes
// source and identity visible together, even when two tools pick one name.
bool Publish(const Project &project, const fs::path &destination, const std::string &id,
             const MaterialDefinition &material, const AssetRecord *copy, const std::string &filename,
             const std::string &expected, std::string &error, const std::string *payload=nullptr, bool navigation=false) {
    const auto stage = fs::path(project.RootDir()) / (".judas-material-" + MintAssetId());
    std::error_code ec;
    if (!fs::create_directory(stage,ec)) return false;
    struct Cleanup {
        fs::path path, asset;
        ~Cleanup() {
            if (path.empty()) return;
            std::error_code ignored;
            fs::remove(asset.string()+kAssetMetaExtension,ignored);
            fs::remove(asset,ignored);
            fs::remove(path,ignored);
        }
    } cleanup{stage,stage/filename};
    const auto file = cleanup.asset.string();
    AssetType type;
    const auto kind = navigation ? AssetType::Navigation : payload ? AssetType::Script : copy ? AssetType::Texture : AssetType::Material;
    if (payload) {
        std::ofstream out(file,std::ios::binary);
        out.write(payload->data(),payload->size());
        out.close();
        std::string hash;
        if (!out || !SceneFingerprintSha256File(file,hash,error) || hash!=SceneFingerprintSha256(*payload))
            return false;
        if (navigation && !AssetDatabase::ValidateAssetFile(file,kind,error)) return false;
    } else if (copy) {
        std::string hash;
        if (!fs::copy_file(copy->path,file,ec) || !SceneFingerprintSha256File(file,hash,error) ||
            hash!=expected || !AssetDatabase::ValidateAssetFile(file,kind,error)) return false;
    } else {
        MaterialDefinition loaded;
        if (!SaveMaterial(file,material,error) || !LoadMaterial(file,loaded,error) ||
            SerializeMaterial(loaded)!=SerializeMaterial(material)) return false;
    }
    std::string loadedId, source;
    if (!AssetDatabase::WriteMeta(file+kAssetMetaExtension,id,kind,"",error) ||
        !AssetDatabase::ReadMeta(file+kAssetMetaExtension,loadedId,type,source,error) ||
        loadedId!=id || type!=kind) return false;
    if (renameat2(AT_FDCWD,stage.c_str(),AT_FDCWD,destination.c_str(),RENAME_NOREPLACE)!=0) return false;
    cleanup.path.clear();
    return true;
}
}

bool EditorScriptProposal::PublishNew(const Project &project, std::string &error) const {
    return Publish(project, destination, id, {}, nullptr, "behaviour.js", {}, error, &proposed);
}

std::string EditorPluginSelection::ProjectAction(EditorContext &c, const JudasProjectEdit &e, bool preview) {
    auto &project=c.project;
    auto &ui=c.panels;
    if (project.ModSession() || !c.assets.ModCatalog().empty()) return "Open a base project to author assets.";
    if (!ValidId(e.source) || !ValidId(e.texture)) return "Invalid asset ID.";
    std::string error, receipt, dependency;
    if (!SceneFingerprintSha256File(project.ProjectFile(),receipt,error)) return "Reload the project file.";
    receipt += SceneFingerprintSha256(Project::SerializeToString(project.Settings()));
    auto match = [&] {
        if (preview) projectReceipt=receipt;
        return projectReceipt==receipt;
    };
    const std::string stale="Project, draft or asset changed. Preview again.";
    auto texture = [&](const char *id) {
        if (!*id) return true;
        if (!PluginComponents::AssetReceipt(c,id,0,dependency)) return false;
        receipt+=dependency;
        return true;
    };
    if (e.op==JUDAS_PROJECT_ICON || e.op==JUDAS_START_CURRENT_SCENE) {
        auto next=project.Settings();
        if (e.op==JUDAS_PROJECT_ICON) {
            if (!texture(e.source)) return "Choose a registered project texture.";
            next.iconAsset=e.source;
            message=*e.source ? "Use texture " + next.iconAsset + " as game icon." : "Restore the default game icon.";
        } else {
            auto path=project.MakeRelative(c.document.Path());
            auto contains=[&](const auto &list){ return std::find(list.begin(),list.end(),path)!=list.end(); };
            if (c.document.IsDirty() || !contains(ui.sceneFiles) || contains(next.excludeScenes) ||
                (!next.exportScenes.empty() && !contains(next.exportScenes)))
                return "Save an included project scene first.";
            next.startupScene=path;
            message="Start in "+path+".";
        }
        if (ui.projectHistory) receipt+=std::to_string(ui.projectHistory->Revision());
        if (!match()) return stale;
        if (preview) return {};
        if (!ui.projectHistory) ui.projectHistory=std::make_shared<ProjectSettingsHistory>();
        ui.projectHistory->Observe(project);
        project.Settings()=std::move(next);
        ui.projectHistory->Observe(project);
        message="Review in Project Settings and Save project.";
        return {};
    }

    const bool copy=e.op==JUDAS_COPY_TEXTURE;
    if (!copy && e.op!=JUDAS_NEW_MATERIAL && e.op!=JUDAS_DRAFT_MATERIAL) return "Unknown project action.";
    MaterialDefinition material;
    const auto *base=c.assets.Find(e.source);
    std::string filename="material.judasmat", expected;
    if (copy) {
        if (!base || !texture(e.source)) return "Choose a project texture to duplicate.";
        filename="texture"+fs::path(base->path).extension().string();
        AssetType kind;
        if (!AssetTypeForExtension(fs::path(filename).extension().string(),kind) || kind!=AssetType::Texture ||
            !SceneFingerprintSha256File(base->path,expected,error)) return "Unsupported texture source.";
        receipt+=expected;
    } else if (*e.source) {
        if (!PluginComponents::AssetReceipt(c,e.source,JUDAS_MATERIAL,dependency) ||
            !LoadMaterial(base->path,material,error)) return "Check source material and texture dependencies.";
        receipt+=dependency;
        if (ui.assetBrowser) {
            auto it=ui.assetBrowser->drafts.find(e.source);
            if (it!=ui.assetBrowser->drafts.end() &&
                (it->second.Dirty() || it->second.saved!=SerializeMaterial(material)))
                return "Save or reload the existing shared draft first.";
        }
    }
    if (!copy && !texture(e.texture)) return "Choose a registered base texture.";
    if (*e.texture) material.maps[0].asset=e.texture;
    for (int i=0;i<3;++i) material.baseColor[i]=e.rgb[i];
    material.metallic=e.metallic;
    material.roughness=e.roughness;
    if (!copy && !ValidateMaterial(material,error)) return error.empty() ? "Invalid material." : error;
    if (e.op==JUDAS_DRAFT_MATERIAL) {
        if (!base) return "Choose a shared material.";
        if (!match()) return stale;
        message="Edit shared draft "+base->relativePath+". Save separately in Assets.";
        if (preview) return {};
        if (!ui.assetBrowser) ui.assetBrowser=std::make_shared<EditorAssetBrowserState>();
        auto &browser=*ui.assetBrowser;
        browser.BindLibrary(c.assets.AssetsDir());
        auto &draft=browser.drafts[e.source];
        if (draft.saved.empty() && !draft.Load(*base)) return "Cannot open material draft.";
        draft.value=std::move(material);
        draft.Record(draft.saved,0);
        resultId=e.source;
    } else {
        if (e.name[48] || !*e.name || std::string(e.name).find_first_not_of(
                "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")!=std::string::npos)
            return "Use a short new folder name with letters, digits, hyphen or underscore.";
        std::error_code ec;
        const auto root=fs::canonical(project.RootDir(),ec);
        if (ec) return "Project unavailable.";
        const auto assets=fs::canonical(project.AssetsDir(),ec);
        const auto relative=assets.lexically_relative(root);
        if (ec || relative.empty() || relative=="." || *relative.begin()==".." ||
            assets!=fs::canonical(c.assets.AssetsDir(),ec) || ec) return "Check project asset directory.";
        const auto destination=assets/e.name;
        if (fs::symlink_status(destination,ec).type()!=fs::file_type::not_found)
            return "That folder already exists. No files replaced.";
        receipt+=destination.string();
        if (!match()) return stale;
        if (preview) {
            resultId=MintAssetId();
            message="Create "+std::string(e.name)+"/"+filename+" and its ID on disk. Outside Scene Undo.";
            return {};
        }
        if (c.assets.Find(resultId) || !Publish(project,destination,resultId,material,copy ? base : nullptr,filename,expected,error))
            return "Cannot publish a fresh asset folder. Check destination and free space. "+error;
        c.requests.rescanAssets=true;
        message=copy ? "Texture copy registered." : "Material created. Assign it separately with Scene Undo.";
    }
    ui.browserSelection=resultId;
    return {};
}

bool PublishEditorNavigation(const Project &project,const std::string &folder,const std::string &id,
                             const std::string &bytes,std::string &error) {
    return Publish(project,fs::path(folder)/("Navigation-"+id),id,{},nullptr,"surface.judasnav",{},error,&bytes,true);
}
