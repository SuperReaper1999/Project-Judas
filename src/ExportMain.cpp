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
    const bool mixed = argc > 1 && std::string(argv[1]) == "--mixed";
    const bool stage = argc > 1 && std::string(argv[1]) == "--stage-content";
    if (stage && argc != 5) {
        std::fputs("usage: judas_export --stage-content project.judasproj fresh-directory Release-runtime\n", stderr);
        return 2;
    }
    if (DesktopScriptCompilerRequired() && (mixed || (!native && argc == 4))) {
        std::fprintf(stderr, "This native desktop build cannot export a mixed or supplied runtime. Use judas_export [--native] project.judasproj package-directory.\n");
        return 2;
    }
    const int first = native || mixed || stage ? 2 : 1;
    if (!stage && argc != first + 2 && !(first == 1 && argc == 4)) {
        std::fputs(DesktopScriptCompilerRequired()
            ? "usage: judas_export [--native] project.judasproj package-directory\n"
            : "usage: judas_export [--native|--mixed] project.judasproj package-directory [Release-runtime]\n",
            stderr);
        return 2;
    }
    Project project; ProjectExportOptions options; ProjectExportResult result; std::string error;
    options.destination = argv[first+1];
    options.compileScripts = native || (argc == 3 && !mixed && DesktopScriptCompilerAvailable());
    options.stageContentOnly = stage;
    if (stage || (first == 1 && argc == 4)) options.runtimeExecutable = argv[first+2];
    if (!project.Load(argv[first], error) || !ExportProject(project, options, result, error)) {
        std::fprintf(stderr, "%s\n", error.c_str()); return 1;
    }
    std::printf("Exported %s: %zu assets, %zu scenes, %ju bytes, %.3f seconds\n",
        result.packageDirectory.c_str(), result.assetCount, result.sceneCount,
        result.bytes, result.seconds);
    return 0;
}
