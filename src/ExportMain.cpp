#include "ProjectExporter.h"
#include "BuildIdentity.h"
#include <cstdio>
#include "AssetDatabase.h"
#include "../third_party/nlohmann/json.hpp"

// Reuse the exporter's registry rules, including stable IDs and untracked
// files. The compiler never has to interpret a project or sidecar format.
static int ScriptIndex(const char *filename) {
    Project project;
    std::string error;
    if (!project.Load(filename, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    AssetDatabase assets;
    assets.Scan(project.RootDir(), project.AssetsDir());
    if (!assets.Problems().empty()) {
        const auto &problem = assets.Problems().front();
        std::fprintf(stderr, "%s: %s\n", problem.path.c_str(), problem.message.c_str());
        return 1;
    }
    auto scripts = nlohmann::json::array();
    for (const auto &[id, record] : assets.Records())
        if (record.type == AssetType::Script)
            scripts.push_back({{"id", id}, {"path", record.relativePath}});
    std::puts(scripts.dump().c_str());
    return 0;
}

int main(int argc, char** argv) {
    if (HandleBuildIdentityArguments(argc, argv, "export")) return 0;
    if (argc == 3 && std::string(argv[1]) == "--script-index") return ScriptIndex(argv[2]);
    const bool native = argc > 1 && std::string(argv[1]) == "--native";
    const bool stage = argc > 1 && std::string(argv[1]) == "--stage-content";
    if (stage && argc != 5) {
        std::fputs("usage: judas_export --stage-content project.judasproj fresh-directory Release-runtime\n", stderr);
        return 2;
    }
    const int first = native || stage ? 2 : 1;
    if (!stage && (argc != first + 2 || std::string(argv[first]).rfind("--", 0) == 0)) {
        std::fputs("Usage: judas_export [--native] project.judasproj package-directory\n"
                   "JudasJS compiles to C++. You cannot export with a supplied runtime or select another script engine.\n", stderr);
        return 2;
    }
    Project project; ProjectExportOptions options; ProjectExportResult result; std::string error;
    options.destination = argv[first+1];
    options.stageContentOnly = stage;
    if (stage) options.runtimeExecutable = argv[first+2];
    if (!project.Load(argv[first], error) || !ExportProject(project, options, result, error)) {
        std::fprintf(stderr, "%s\n", error.c_str()); return 1;
    }
    std::printf("Exported %s: %zu assets, %zu scenes, %ju bytes, %.3f seconds\n",
        result.packageDirectory.c_str(), result.assetCount, result.sceneCount,
        result.bytes, result.seconds);
    for (const auto &warning : result.restoreWarnings)
        std::fprintf(stderr, "%s\n", warning.c_str());
    return 0;
}
