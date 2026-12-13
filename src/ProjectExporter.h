#pragma once
#include "Project.h"
#include <cstdint>

// Source desktops compile every export. Migration hosts can still choose
// between compiling the project and copying a matching Release runtime.
bool DesktopScriptCompilerRequired();
bool DesktopScriptCompilerAvailable();

struct ProjectExportOptions {
    std::string destination; // exact package directory, not its parent
    std::string runtimeExecutable; // mixed export only, defaults to sibling Release judas
    std::string engineDataRoot; // empty: resolve installed/development engine data
    bool compileScripts = DesktopScriptCompilerRequired();
};
struct ProjectExportResult {
    std::string packageDirectory;
    std::size_t assetCount = 0, sceneCount = 0;
    std::uintmax_t bytes = 0;
    std::uintmax_t assetBytes=0,deduplicatedBytes=0,excludedAssetBytes=0;
    double seconds = 0;
};
// Linux desktop baseline. Copies a verified Release runtime, all registered
// assets by default, or opt-in dependency closure with explicit runtime roots. Transactional
// staging: existing packages are replaced, arbitrary directories are refused.
bool ExportProject(const Project& project, const ProjectExportOptions& options,
                   ProjectExportResult& result, std::string& error);

class Scene;class AssetDatabase;
// Shared eager typed reference/freshness validation, used by export and mod
// preflight. Modules are compiled/resolved, never evaluated here.
bool ValidateSceneContent(const Scene&,const AssetDatabase&,const ProjectClassification&,const ProjectNavigation&,std::string&);
