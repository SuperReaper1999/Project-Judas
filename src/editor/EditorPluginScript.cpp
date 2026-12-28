#include "EditorPluginScript.h"
#include "EditorPluginComponents.h"
#include "EditorContext.h"
#include "EditorPanels.h"
#include "PlatformServices.h"
#include "Project.h"
#include "SceneFingerprint.h"
#include "ScriptTools.h"
#include "TextLayout.h"
#include <filesystem>
#include <fstream>

namespace {
namespace fs = std::filesystem;
using Records = std::map<AssetId,AssetRecord>;

std::string Snapshot(EditorContext &c, Records &records, std::string &stamp) {
    if (!c.sourceEditor || c.sourceEditor->editing || !c.panels.editScriptAsset.empty())
        return "Finish the open script edit first.";
    if (c.project.ModSession() || !c.assets.ModCatalog().empty() || !c.assets.Problems().empty())
        return "Use a base project with a clean asset library.";
    std::string error;
    if (!SceneFingerprintSha256File(c.project.ProjectFile(),stamp,error)) return "Reload the project.";
    stamp+=SceneFingerprintSha256(Project::SerializeToString(c.project.Settings()));
    uintmax_t bytes=0;
    for (const auto &[key,record] : c.assets.Records()) {
        if (record.type!=AssetType::Script) continue;
        std::string hash;
        std::error_code ec;
        const auto size=fs::file_size(record.path,ec);
        if (ec || size>1024*1024 || (bytes+=size)>2*1024*1024 || records.size()>=64)
            return "Script checks support up to 64 modules, 1 MiB each and 2 MiB total.";
        if (!PluginComponents::AssetReceipt(c,key,JUDAS_SCRIPT,hash)) return "Check source and metadata for "+record.relativePath;
        stamp+=SceneFingerprintSha256(hash);
        records.emplace(key,record);
    }
    return {};
}
bool ValidSource(const std::string &text) {
    std::string error;
    return text.size()<=JUDAS_SCRIPT_BYTES && text.find('\0')==std::string::npos && ValidTextUTF8(text,error);
}
}

EditorScriptProposal::~EditorScriptProposal() {
    compiler.reset();
    std::error_code ignored;
    if (!scratch.empty()) fs::remove(scratch,ignored);
}

std::string EditorScriptProposal::Read(EditorContext &c,const std::string &key) {
    Records records;
    if (auto why=Snapshot(c,records,baseline); !why.empty()) return why;
    auto it=records.find(key);
    if (it==records.end()) return "Select a registered local script.";
    std::ifstream in(it->second.path,std::ios::binary);
    original.assign(std::istreambuf_iterator<char>(in),{});
    if (!in || !ValidSource(original)) return "Read requires UTF-8 source up to 64 KiB.";
    id=key;
    return {};
}

std::string EditorScriptProposal::Check(EditorContext &c,const JudasScriptEdit &edit) {
    if (!JudasCompiled::ModuleHost::load) return "Native script compiler unavailable.";
    if (!edit.length || edit.length>JUDAS_SCRIPT_BYTES) return "Submit 1 to 65536 bytes.";
    proposed.assign(edit.buffer,edit.length);
    if (!ValidSource(proposed)) return "Invalid UTF-8 or embedded zero.";
    Records records;
    if (auto why=Snapshot(c,records,receipt); !why.empty()) return why;
    if (*edit.id) {
        if (id!=edit.id || receipt!=baseline || *edit.name) return "Read the current script before editing.";
    } else {
        if (!*edit.name || edit.name[48] || std::string(edit.name).find_first_not_of(
              "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")!=std::string::npos)
            return "Choose a fresh folder with letters, digits, hyphen or underscore.";
        std::error_code ec;
        const auto root=fs::canonical(c.project.RootDir(),ec);
        if (ec) return "Project unavailable.";
        const auto assets=fs::canonical(c.project.AssetsDir(),ec);
        const auto rel=assets.lexically_relative(root);
        if (ec || rel.empty() || rel=="." || *rel.begin()==".." || assets!=fs::canonical(c.assets.AssetsDir(),ec) || ec)
            return "Unsafe project assets directory.";
        destination=(assets/edit.name).string();
        if (fs::symlink_status(destination,ec).type()!=fs::file_type::not_found)
            return "Choose an unused destination folder.";
        id=MintAssetId();
        if (c.assets.Find(id)) return "Asset ID collision.";
        auto &record=records[id];
        record.type=AssetType::Script;
        record.id=id;
        record.relativePath=(rel/edit.name/"behaviour.js").generic_string();
    }
    uintmax_t total=proposed.size();
    for (const auto &[key,record] : records)
        if (key!=id) total+=fs::file_size(record.path);
    if (records.size()>64 || total>2*1024*1024) return "Proposed script exceeds project check budget.";
    scratch=CreateImportStagingFile(fs::canonical(fs::temp_directory_path())/"judas-source.js");
    std::ofstream out(scratch,std::ios::binary);
    out.write(proposed.data(),proposed.size());
    out.close();
    std::string error,hash;
    if (!out || !SceneFingerprintSha256File(scratch,hash,error) || hash!=SceneFingerprintSha256(proposed))
        return "Cannot stage complete source.";
    records.at(id).path=scratch;
    if (!overlay.SetEffectiveRecords(std::move(records),{},{},error)) return error;
    deadline=std::chrono::steady_clock::now()+std::chrono::seconds(90);
    compiler=JudasCompiled::ModuleHost::load(overlay,error);
    if (!compiler) return error.empty() ? "Compiler unavailable." : error;
    return {};
}

std::string EditorScriptProposal::Verify(EditorContext &c) const {
    Records records;
    std::string now;
    if (auto why=Snapshot(c,records,now); !why.empty()) return why;
    if (now!=receipt) return "Project or scripts changed. Read and check again.";
    if (!destination.empty()) {
        std::error_code ec;
        if (fs::symlink_status(destination,ec).type()!=fs::file_type::not_found ||
            fs::canonical(c.project.AssetsDir(),ec)!=fs::path(destination).parent_path() || ec || c.assets.Find(id))
            return "Destination or identity changed. Nothing published.";
    }
    return {};
}

std::string EditorScriptProposal::Apply(EditorContext &c) {
    if (auto why=Verify(c); !why.empty()) return why;
    if (!destination.empty()) {
        std::string error;
        if (!PublishNew(c.project,error)) return "Cannot publish script and metadata. "+error;
        c.requests.rescanAssets=true;
    } else {
        auto &tools=*c.sourceEditor;
        const auto *record=c.assets.Find(id);
        if (!record || !tools.OpenForEditing(record->relativePath,c.assets)) return "Cannot open source draft.";
        if (tools.loadedBytes!=original || tools.edit.size()<=proposed.size()) {
            tools.editing=false;
            return "Source editor snapshot differs. Read from disk first.";
        }
        std::string error;
        if (!SceneFingerprintSha256File(record->path+kAssetMetaExtension,tools.checkedMeta,error)) {
            tools.editing=false;
            return "Reload script metadata.";
        }
        tools.checkedAsset=id;
        tools.edit.assign(tools.edit.size(),0);
        std::copy(proposed.begin(),proposed.end(),tools.edit.begin());
        c.panels.showScriptTools=true;
        c.panels.focusCommandWindow="JudasJS developer tools";
    }
    c.panels.browserSelection=id;
    return {};
}
