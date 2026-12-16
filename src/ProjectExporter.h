#pragma once
#include "Project.h"
#include <cstdint>
#include <vector>

struct ProjectExportOptions {
    std::string destination; // exact package directory, not its parent
    std::string runtimeExecutable; // matching Release tool for cross-target staging only
    std::string engineDataRoot; // empty: resolve installed/development engine data
    // Android/Web take a fresh validated snapshot, then compile for the target.
    bool stageContentOnly = false;
};
struct ProjectExportResult {
    std::string packageDirectory;
    std::size_t assetCount = 0, sceneCount = 0;
    std::uintmax_t bytes = 0;
    std::uintmax_t assetBytes=0,deduplicatedBytes=0,excludedAssetBytes=0;
    double seconds = 0;
    std::vector<std::string> restoreWarnings;
};
// Linux desktop baseline. Compiles a fixed Release runtime, all registered
// assets by default, or opt-in dependency closure with explicit runtime roots. Transactional
// staging: existing packages are replaced, arbitrary directories are refused.
bool ExportProject(const Project& project, const ProjectExportOptions& options,
                   ProjectExportResult& result, std::string& error);

class Scene;class AssetDatabase;
// Shared eager typed reference/freshness validation, used by export and mod
// preflight. Modules are compiled/resolved, never evaluated here.
bool ValidateSceneContent(const Scene&,const AssetDatabase&,const ProjectClassification&,const ProjectNavigation&,std::string&);
