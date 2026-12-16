#include <iomanip>
#include <charconv>
#include <set>
#include "Project.h"
#include "BuildIdentity.h"
#include "SaveEvolution.h"
#include "AuthoringJSON.h"
#include "modding/ModRuntime.h"
#include "NamedAuthoring.h"
#include "AssetDatabase.h"

#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <vector>
#include <cstring>

namespace fs = std::filesystem;

namespace {
std::string Quote(const std::string& s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out + "\"";
}

// Tokenizer shared in spirit with the scene format: whitespace-separated,
// quoted strings with \" and \\ escapes, # comments.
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

std::string Generic(const fs::path& p) { return p.generic_string(); }
}  // namespace

std::string Project::SerializeToString(const ProjectSettings& s) {
    std::string out = "JudasProject " + std::to_string(kProjectFormatVersion) + "\n";
    out += "name " + Quote(s.name) + "\n";
    if(s.editor2D)out += "editor-2d \"true\"\n";
    out += "basic-water " + Quote(s.basicWater ? "true" : "false") + "\n";
    out += "water-swimming " + Quote(s.waterSwimming ? "true" : "false") + "\n";
    out += "advanced-fluid-dynamics " + Quote(s.advancedFluidDynamics ? "true" : "false") + "\n";
    if(s.visualBudgetMiB)out+="visual-budget-mib "+Quote(std::to_string(s.visualBudgetMiB))+"\n";
    if(!s.modContract.empty())out+="mod-contract "+Quote(s.modContract)+"\n";
    if (!s.audio.groups.empty()) out += "audio-groups " + Quote(s.audio.Serialize()) + "\n";
    if (!s.iconAsset.empty()) out += "icon-asset " + Quote(s.iconAsset) + "\n";
    if(!s.worldManifest.empty()) out += "world-manifest " + Quote(s.worldManifest) + "\n";
    if(s.exportAssetPolicy!="all")out+="export-asset-policy "+Quote(s.exportAssetPolicy)+"\n";
    if(!s.runtimeAssets.empty()){std::ostringstream roots;for(const auto& id:s.runtimeAssets)roots<<std::quoted(id)<<' ';out+="runtime-assets "+Quote(roots.str())+"\n";}
    if(!s.startupUIAssets.empty()){std::ostringstream roots;for(const auto& id:s.startupUIAssets)roots<<std::quoted(id)<<' ';out+="startup-ui-assets "+Quote(roots.str())+"\n";}
    auto sceneList=[&](const char* key,const std::vector<std::string>& paths){if(paths.empty())return;std::ostringstream list;for(const auto& path:paths)list<<std::quoted(path)<<' ';out+=std::string(key)+" "+Quote(list.str())+"\n";};sceneList("export-scenes",s.exportScenes);sceneList("exclude-scenes",s.excludeScenes);
    out += "startup-scene " + Quote(s.startupScene) + "\n";
    out += "assets-dir " + Quote(s.assetsDir) + "\n";
    out += "scenes-dir " + Quote(s.scenesDir) + "\n";
    out += "saves-dir " + Quote(s.savesDir) + "\n";
    if(!s.saveEvolution.empty())out += "save-evolution " + Quote(s.saveEvolution) + "\n";
    if(!s.saveIdentity.empty())out += "save-identity " + Quote(s.saveIdentity) + "\n";
    if(s.saveMode!="world")out+="save-mode "+Quote(s.saveMode)+"\n";
    if(s.progressVersion!=1)out+="progress-version "+Quote(std::to_string(s.progressVersion))+"\n";
    if(s.androidPermissions!=std::vector<std::string>{"internet","vibrate"}){
        std::string permissions;
        for(const auto& id:s.androidPermissions)permissions+=(permissions.empty()?"":" ")+id;
        out+="android-permissions "+Quote(permissions)+"\n";
    }
    out += "input-map " + Quote(s.input.Serialize()) + "\n";
    if (!s.classification.IsDefault()) out += "classification " + Quote(s.classification.Serialize()) + "\n";
    out += "navigation " + Quote(s.navigation.Serialize()) + "\n";
    if(!s.localization.locales.empty()||!s.localization.fonts.empty())out += "localization " + Quote(s.localization.Encode()) + "\n";
    return out;
}

bool Project::ParseFromString(const std::string& text, ProjectSettings& outSettings, std::string& outError) {
    if(IsNamedDocument(text)){std::string legacy;if(!NamedToLegacy(text,"project",legacy,outError,false))return false;return ParseFromString(legacy,outSettings,outError);}
    std::istringstream stream(text);
    std::string line;
    std::size_t lineNumber = 0;
    bool headerSeen = false;
    std::map<std::string, std::string> values;
    while (std::getline(stream, line)) {
        ++lineNumber;
        std::vector<std::pair<std::string, bool>> tokens;
        std::string error;
        if (!Tokenize(line, tokens, error)) {
            outError = "project line " + std::to_string(lineNumber) + ": " + error;
            return false;
        }
        if (tokens.empty()) continue;
        if (!headerSeen) {
            if (tokens.size() != 2 || tokens[0].first != "JudasProject" || tokens[0].second) {
                outError = "project line " + std::to_string(lineNumber) + ": expected 'JudasProject <version>'";
                return false;
            }
            if (tokens[1].first != std::to_string(kProjectFormatVersion)) {
                outError = "project line " + std::to_string(lineNumber) + ": unsupported project version " +
                           tokens[1].first + " (this build reads version " + std::to_string(kProjectFormatVersion) + ")";
                return false;
            }
            headerSeen = true;
            continue;
        }
        if (tokens.size() != 2 || tokens[0].second || !tokens[1].second) {
            outError = "project line " + std::to_string(lineNumber) + ": expected 'key \"value\"'";
            return false;
        }
        if (values.count(tokens[0].first)) {
            outError = "project line " + std::to_string(lineNumber) + ": duplicate key '" + tokens[0].first + "'";
            return false;
        }
        values[tokens[0].first] = tokens[1].first;
    }
    if (!headerSeen) {
        outError = "project file is empty or has no 'JudasProject <version>' header";
        return false;
    }
    ProjectSettings s;
    const char* required[] = {"name", "startup-scene", "assets-dir", "scenes-dir", "saves-dir"};
    for (const char* key : required) {
        if (!values.count(key)) {
            outError = "project file is missing required key '" + std::string(key) + "'";
            return false;
        }
    }
    for (const auto& [key, value] : values) {
        if(key=="mod-contract"){try{if(value.size()>1024*1024||!AuthoringJSON::parse(value).is_object())throw std::runtime_error("invalid bounded mod contract");s.modContract=value;}catch(const std::exception& e){outError=e.what();return false;}}
        else if (key == "basic-water" || key == "water-swimming" || key == "advanced-fluid-dynamics") {
            if (value!="true" && value!="false") {outError=key+" must be true or false";return false;}
            bool& setting=key=="basic-water"?s.basicWater:key=="water-swimming"?s.waterSwimming:s.advancedFluidDynamics;
            setting=value=="true";
        }
        else if (key == "name") s.name = value;
        else if(key=="editor-2d") {
            if(value!="true"&&value!="false"){outError="editor-2d must be true or false";return false;}
            s.editor2D=value=="true";
        }
        else if (key == "audio-groups") {if(!ProjectAudioSettings::Parse(value,s.audio,outError))return false;}
        else if (key == "icon-asset") s.iconAsset = value;
        else if(key=="visual-budget-mib"){try{size_t n=0;auto x=std::stoul(value,&n);if(n!=value.size()||x>65536)throw std::runtime_error("range");s.visualBudgetMiB=unsigned(x);}catch(...){outError="visual-budget-mib requires 0..65536";return false;}}
        else if(key=="export-asset-policy"){if(value!="all"&&value!="closure"){outError="export asset policy must be all or closure";return false;}s.exportAssetPolicy=value;}
        else if(key=="runtime-assets"){std::istringstream list(value);std::string id;std::set<std::string> seen;while(list>>std::quoted(id)){if(!IsValidAssetId(id)||!seen.insert(id).second){outError="invalid/duplicate runtime asset root";return false;}s.runtimeAssets.push_back(id);}if(!list.eof()){outError="invalid runtime asset list";return false;}}
        else if(key=="startup-ui-assets"){
            std::istringstream list(value);
            std::string id;
            std::set<std::string> seen;
            while(list>>std::quoted(id)){
                if(!IsValidAssetId(id)||!seen.insert(id).second||seen.size()>2048){
                    outError="startup-ui-assets requires up to 2048 unique asset IDs";return false;
                }
                s.startupUIAssets.push_back(id);
            }
            if(!list.eof()){outError="invalid startup-ui-assets list";return false;}
        }
        else if(key=="export-scenes"||key=="exclude-scenes"){std::istringstream list(value);std::string path;std::set<std::string> seen;auto& paths=key=="export-scenes"?s.exportScenes:s.excludeScenes;while(list>>std::quoted(path)){if(path.empty()||std::filesystem::path(path).is_absolute()||std::filesystem::path(path).lexically_normal().generic_string()!=path||path.find("..")!=std::string::npos||!seen.insert(path).second){outError="invalid/duplicate export scene path";return false;}paths.push_back(path);}if(!list.eof()){outError="invalid export scene list";return false;}}
        else if (key == "startup-scene") s.startupScene = value;
        else if (key == "assets-dir") s.assetsDir = value;
        else if (key == "scenes-dir") s.scenesDir = value;
        else if (key == "saves-dir") s.savesDir = value;
        else if(key=="save-evolution"){if(!ValidateSaveEvolution(value,outError))return false;s.saveEvolution=value;}
        else if(key=="save-mode"){
            if(value!="off"&&value!="progress"&&value!="world"){outError="save-mode requires off, progress or world";return false;}
            s.saveMode=value;
        }
        else if(key=="progress-version"){
            const auto end=value.data()+value.size();
            const auto result=std::from_chars(value.data(),end,s.progressVersion);
            if(result.ec!=std::errc{}||result.ptr!=end||s.progressVersion<1||s.progressVersion>65535){
                outError="progress-version requires 1..65535";return false;
            }
        }
        else if(key=="android-permissions"){
            static const std::set<std::string> supported{"internet","vibrate","location","preciseLocation","camera","microphone","notifications"};
            std::set<std::string> seen;
            s.androidPermissions.clear();
            std::istringstream names(value);
            for(std::string id;names>>id;){
                if(!supported.count(id)||!seen.insert(id).second){outError="unknown or duplicate Android permission: "+id;return false;}
                s.androidPermissions.push_back(id);
            }
            if(seen.count("location")&&seen.count("preciseLocation")){outError="choose one Android location precision";return false;}
        }
        else if(key=="save-identity"){if(value.size()!=64||value.find_first_not_of("0123456789abcdef")!=std::string::npos){outError="invalid save identity";return false;}s.saveIdentity=value;}

        else if (key == "world-manifest") { s.worldManifest=value; }
        else if (key == "localization") { if(!ProjectLocalization::Parse(value,s.localization,outError))return false; }
        else if (key == "navigation") { if(!ProjectNavigation::Parse(value,s.navigation,outError))return false; }
        else if (key == "classification") { if(!ProjectClassification::Parse(value,s.classification,outError))return false; }
        else if (key == "input-map") { if(!InputMap::Parse(value,s.input,outError)) return false; }
        else {
            outError = "project file has unknown key '" + key + "'";
            return false;
        }
    }
    for (const std::string* dir : {&s.assetsDir, &s.scenesDir, &s.savesDir}) {
        if (dir->empty() || fs::path(*dir).is_absolute() || dir->find("..") != std::string::npos) {
            outError = "project directories must be non-empty relative paths inside the project";
            return false;
        }
    }
    if (!s.startupScene.empty() && (fs::path(s.startupScene).is_absolute() || s.startupScene.find("..") != std::string::npos)) {
        outError = "startup-scene must be a project-relative path";
        return false;
    }
    outSettings = s;
    return true;
}

bool Project::Load(const std::string& projectFilePath, std::string& outError) {
    std::ifstream file(projectFilePath, std::ios::binary);
    if (!file) {
        outError = "could not open project file: " + projectFilePath;
        return false;
    }
    std::stringstream buffer;
    buffer << file.rdbuf();
    ProjectSettings settings;
    if (!ParseFromString(buffer.str(), settings, outError)) {
        outError = projectFilePath + ": " + outError;
        return false;
    }
    m_settings = settings;
    m_savedSettings = SerializeToString(settings);
    m_loadedSource=buffer.str();m_hasLoadedSource=true;
    m_runtimeSaveDirectory.clear();
    m_projectFile = Generic(fs::absolute(projectFilePath).lexically_normal());
    m_rootDir = Generic(fs::path(m_projectFile).parent_path());
    return true;
}

bool Project::IsDirty() const {
    return IsLoaded() && SerializeToString(m_settings) != m_savedSettings;
}
bool Project::DiscardSettings(std::string& error) {
    ProjectSettings saved;
    if(!ParseFromString(m_savedSettings,saved,error))return false;
    m_settings=std::move(saved);return true;
}
bool Project::Save(std::string& outError) const {
    if(!m_settings.input.Validate(outError)||!m_settings.classification.Validate(outError)||!m_settings.navigation.Validate(outError)||!m_settings.localization.Validate(outError)||!m_settings.audio.Validate(outError))return false;
    if (m_projectFile.empty()) {
        outError = "project has no file path";
        return false;
    }
    if(m_hasLoadedSource){std::ifstream input(m_projectFile,std::ios::binary);std::string current(std::istreambuf_iterator<char>(input),{});if(current!=m_loadedSource){outError="Project changed externally; reload or Save As a reviewed copy";return false;}}
    if(!WriteAuthoredDocument(m_projectFile,SerializeToString(m_settings),"project",outError))return false;
    std::ifstream input(m_projectFile,std::ios::binary);m_loadedSource.assign(std::istreambuf_iterator<char>(input),{});m_savedSettings=SerializeToString(m_settings);return true;
}

bool Project::SaveAs(const std::string& projectFilePath, std::string& outError) {
    auto oldFile=m_projectFile,oldRoot=m_rootDir,oldSource=m_loadedSource,oldSettings=m_savedSettings;bool oldLoaded=m_hasLoadedSource;
    m_projectFile = Generic(fs::absolute(projectFilePath).lexically_normal());m_rootDir = Generic(fs::path(m_projectFile).parent_path());m_hasLoadedSource=false;
    if(Save(outError)){m_hasLoadedSource=true;return true;}m_projectFile=oldFile;m_rootDir=oldRoot;m_loadedSource=oldSource;m_savedSettings=oldSettings;m_hasLoadedSource=oldLoaded;return false;
}

bool Project::CreateNew(const std::string& rootDir, const std::string& name, Project& outProject, std::string& outError) {
    if (name.empty()) {
        outError = "a project needs a name";
        return false;
    }
    std::error_code ec;
    fs::create_directories(rootDir, ec);
    if (ec) {
        outError = "could not create project directory: " + rootDir;
        return false;
    }
    for (const auto& entry : fs::directory_iterator(rootDir, ec)) {
        if (entry.path().extension() == kProjectFileExtension) {
            outError = "directory already contains a project: " + Generic(entry.path());
            return false;
        }
    }
    Project project;
    project.m_settings = ProjectSettings{};
    project.m_settings.androidPermissions.clear();
    // Authored identity survives renames/exports; unrelated same-name projects
    // must not share player slots. Existing projects retain their legacy identity.
    project.m_settings.saveIdentity = MintAssetId() + MintAssetId();
    project.m_settings.name = name;
    std::string fileStem;
    for (char c : name) fileStem += (std::isalnum(static_cast<unsigned char>(c)) ? c : '_');
    const fs::path file = fs::path(rootDir) / (fileStem + kProjectFileExtension);
    fs::create_directories(fs::path(rootDir) / project.m_settings.assetsDir, ec);
    fs::create_directories(fs::path(rootDir) / project.m_settings.scenesDir, ec);
    fs::create_directories(fs::path(rootDir) / project.m_settings.savesDir, ec);
    if (!project.SaveAs(Generic(file), outError)) return false;
    outProject = project;
    return true;
}

std::string Project::FindProjectFileFor(const std::string& startPath) {
    std::error_code ec;
    fs::path dir = fs::absolute(startPath, ec);
    if (!fs::is_directory(dir, ec)) dir = dir.parent_path();
    while (!dir.empty()) {
        std::vector<fs::path> found;
        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            if (entry.is_regular_file() && entry.path().extension() == kProjectFileExtension) found.push_back(entry.path());
        }
        if (found.size() == 1) return Generic(found[0].lexically_normal());
        if (found.size() > 1) return std::string();
        const fs::path parent = dir.parent_path();
        if (parent == dir) break;
        dir = parent;
    }
    return std::string();
}

std::string Project::Resolve(const std::string& projectRelative) const {
    if (projectRelative.empty()) return std::string();
    if(m_modSession){auto i=m_modSession->sceneFiles.find(projectRelative);if(i!=m_modSession->sceneFiles.end())return i->second;}
    if (fs::path(projectRelative).is_absolute()) return Generic(fs::path(projectRelative).lexically_normal());
    return Generic((fs::path(m_rootDir) / projectRelative).lexically_normal());
}

std::string Project::AssetsDir() const { return Resolve(m_settings.assetsDir); }
std::string Project::ScenesDir() const { return Resolve(m_settings.scenesDir); }
std::string Project::SavesDir() const { return m_runtimeSaveDirectory.empty() ? Resolve(m_settings.savesDir) : m_runtimeSaveDirectory; }
std::string Project::StartupScenePath() const {
    return m_settings.startupScene.empty() ? std::string() : Resolve(m_settings.startupScene);
}

std::string Project::MakeRelative(const std::string& path) const {
    if(m_modSession)for(auto& [logical,physical]:m_modSession->sceneFiles)if(physical==path)return logical;
    std::error_code ec;
    const fs::path absolute = fs::absolute(path, ec).lexically_normal();
    const fs::path root = fs::path(m_rootDir).lexically_normal();
    const fs::path relative = absolute.lexically_relative(root);
    if (relative.empty() || relative.string().rfind("..", 0) == 0) return Generic(absolute);
    return Generic(relative);
}
