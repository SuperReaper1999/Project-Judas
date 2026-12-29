#include "AssetDatabase.h"
#include "JudasNativePlayConfig.h"
#include "ScriptSystem.h"
#include "ToolJob.h"
#include "scripting/compiled/ModuleHost.h"
#include "scripting/compiled/ModImage.h"
#include "scripting/compiled/Values.h"
#include "scripting/compiled/NativeDebugger.h"
#include "../../../third_party/nlohmann/json.hpp"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <thread>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using Host = JudasCompiled::ModuleHost;
using Module = JudasCompiled::Module;
using Json = nlohmann::json;

// Installed SDKs and local builds both keep their compiler adjacent to
// the tools. Only the local build knows the source asset root and node path.
bool localBuild() {
#ifdef JUDAS_BIN_DIRECTORY
    return false;
#else
    return fs::read_symlink("/proc/self/exe").parent_path() == PlayConfig::build;
#endif
}
fs::path compilerRoot() {
    auto prefix = fs::read_symlink("/proc/self/exe").parent_path();
#ifdef JUDAS_BIN_DIRECTORY
    prefix = prefix.parent_path();
#endif
    return prefix / "share/judas/compiler";
}
fs::path cacheRoot() {
    const char *cache = std::getenv("XDG_CACHE_HOME");
    if (cache && fs::path(cache).is_absolute())
        return fs::path(cache) / "judas";
    const char *home = std::getenv("HOME");
    if (!home || !fs::path(home).is_absolute())
        throw std::runtime_error("Native compiler needs an absolute XDG_CACHE_HOME or HOME");
    return fs::path(home) / ".cache/judas";
}
// Never look for native libraries in a project. Only accept a private, owned
// cache. Keep the lock through loading and clean up
// only this call's mkdtemp directory, even when the compiler rejects a file.
struct Request {
    int lock = -1;
    fs::path stage;
    ToolJob tool; // same bounded, cancellable process group as browser export
    Json job;
    Request() = default;
    Request(const Request &) = delete;
    ~Request() {
        tool.Stop();
        std::error_code ignored;
        if (!stage.empty())
            fs::remove_all(stage, ignored);
        if (lock >= 0)
            close(lock);
    }
    void Begin() {
        auto cache = cacheRoot() / "editor-play";
        fs::create_directories(cache.parent_path());
        if (fs::canonical(cache.parent_path()) != cache.parent_path())
            throw std::runtime_error("Native Play cache parent must not be a symlink");
        if (mkdir(cache.c_str(), 0700) != 0 && errno != EEXIST)
            throw std::runtime_error("Cannot create " + cache.string());
        lock = open(cache.c_str(), O_DIRECTORY | O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
        struct stat info {};
        if (lock < 0 || fstat(lock, &info) != 0 || info.st_uid != geteuid() || (info.st_mode & 0077))
            throw std::runtime_error("Native Play needs a private, owner-only directory at " + cache.string());
        if (flock(lock, LOCK_EX | LOCK_NB) != 0)
            throw std::runtime_error("Another process is compiling JudasJS. Retry when it finishes.");
        auto temp = (cache / "compile-XXXXXX").string();
        if (!mkdtemp(temp.data()))
            throw std::runtime_error("Cannot create Native Play staging directory");
        stage = temp;
    }
};

Json Snapshot(const AssetDatabase &assets) {
    auto input = Json::array();
    for (const auto &[id, record] : assets.Records()) {
        if (record.type != AssetType::Script)
            continue;
        // SetEffectiveRecords validates that replacement aliases share
        // owner, file and type. Compile and count the namespace only once.
        if (record.readOnly && !record.owner.empty() && !assets.ModCatalog().empty() &&
            assets.FindByRelativePath(record.relativePath) != &record)
            continue;
        const auto path = fs::absolute(record.path);
        if (record.missing || !IsValidAssetId(id) || !fs::is_regular_file(path) || fs::canonical(path) != path ||
            fs::file_size(path) > 1024 * 1024)
            throw std::runtime_error("Missing, linked or oversized script " + record.relativePath);
        std::ifstream file(path, std::ios::binary);
        std::string source{std::istreambuf_iterator<char>(file), {}};
        if (!file || source.size() != fs::file_size(path))
            throw std::runtime_error("Cannot read " + record.relativePath);
        input.push_back({{"id", id}, {"path", record.relativePath}, {"source", std::move(source)}});
    }
    return input;
}

struct Libraries {
    std::vector<void *> libraries;
    std::vector<Module> modules;
    ~Libraries() {
        modules.clear();
        for (auto *handle : libraries)
            dlclose(handle);
    }

    void Add(const fs::path &file, const Json &input, const AssetDatabase &assets) {
        void *library = dlopen(file.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!library)
            throw std::runtime_error(input.at("path").get<std::string>() + ": " + dlerror());
        libraries.push_back(library);
        auto fill = reinterpret_cast<void (*)(Module *)>(dlsym(library, "judasPlayModule"));
        if (!fill)
            throw std::runtime_error("Missing native Play module entry point");
        Module module{};
        fill(&module);
        if (!module.link || module.id != input.at("id").get_ref<const std::string &>() ||
            module.path != input.at("path").get_ref<const std::string &>() ||
            module.source != input.at("source").get_ref<const std::string &>())
            throw std::runtime_error("Native Play cache mismatch for " + input.at("path").get<std::string>());
        for (auto dependency : module.imports)
            if (dependency != "judas" &&
                !assets.ModuleImportAllowed(std::string(module.path), std::string(dependency)))
                throw std::runtime_error("Disallowed import in " + std::string(module.path) + " of " +
                                         std::string(dependency));
        modules.push_back(std::move(module));
    }
};

struct Image final : Host {
    std::shared_ptr<Libraries> loading = std::make_shared<Libraries>();
    std::unique_ptr<Request> request;
    const Clock::time_point start = Clock::now();

    Image() { image = Pinned(loading, &loading->modules); }
    ~Image() override {
        if (active == this) active = nullptr;
    }
    bool Poll(const AssetDatabase &, std::string &, bool) override;
};

std::unique_ptr<Image> Begin(const AssetDatabase &assets, std::string &error, bool standaloneMod=false) {
    error.clear();
    try {
        auto image = std::make_unique<Image>();
        auto input = Snapshot(assets);
        if (input.empty()) {
            image->summary = "Native Play | No JudasJS scripts";
            return image;
        }
        image->summary = "Checking " + std::to_string(input.size()) + " JudasJS modules...";
        image->request = std::make_unique<Request>();
        auto &request = *image->request;
        request.Begin();
        const auto &stage = request.stage;
        request.job = {{"compiler", PlayConfig::compiler}, {"flags", PlayConfig::flags},
                       {"toolchain", PlayConfig::toolchain}, {"inputs", PlayConfig::inputs},
                       {"stamp", PlayConfig::stamp}, {"assets", std::move(input)}};
        if (standaloneMod) {
            request.job["standaloneMod"] = true;
            request.job["flags"].push_back(std::string("-DJUDAS_MOD_ENTRY=judasMod_") + PlayConfig::modAbi);
        }
        request.job["installed"] = true;
        std::ofstream out(stage / "request.json", std::ios::binary);
        out << request.job.dump();
        out.close();
        if (!out)
            throw std::runtime_error("Cannot write Native Play request");
        const auto helper = compilerRoot() / "scripts/native_play.mjs";
        std::vector<std::string> arguments{helper.string(), stage.string()};
        const bool local = localBuild();
        if (!local)
            arguments.insert(arguments.begin(), (helper.parent_path() / "authoring_node.sh").string());
        if (!request.tool.Start(local ? PlayConfig::node : "/bin/sh", arguments, stage / "compiler.log",
                                std::chrono::minutes(15)))
            throw std::runtime_error(request.tool.Status());
        return image;
    } catch (const std::exception &exception) {
        error = exception.what();
        return {};
    }
}

bool Image::Poll(const AssetDatabase &assets, std::string &error, bool wait) {
    error.clear();
    if (!request)
        return true;
    try {
        auto &tool = request->tool;
        while (tool.Running()) {
            tool.Poll();
            if (tool.Running()) {
                if (!wait) {
                    if (!tool.Output().empty())
                        summary = tool.Output().substr(tool.Output().find_last_of('\n') + 1);
                    return false;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        }
        if (!tool.Succeeded()) {
            const auto &output = tool.Output();
            const auto at = output.rfind("\nFailed: ");
            error = output.empty() ? tool.Status() : at == std::string::npos ? output : output.substr(at+9);
            return true;
        }
        const auto &stage = request->stage;
        auto result = Json::parse(std::ifstream(stage / "result.json"));
        const auto &scripts = request->job.at("assets");
        if (scripts != Snapshot(assets))
            throw std::runtime_error("Scripts changed during compilation. Retry to build the new source.");
        restoreWarnings = result.at("restoreWarnings").get<std::vector<std::string>>();
        result.erase("restoreWarnings"); // The host doesn't know the project's save policy.
        const bool preparing = request->job.value("standaloneMod",false);
        loading->libraries.reserve(scripts.size());
        for (size_t i = 0; i < scripts.size(); ++i) {
            const auto file = stage / (std::to_string(i) + ".so");
            if (preparing) {
                const auto id = scripts.at(i).at("id").get<std::string>();
                const auto *record = assets.Find(id);
                if (record && !record->owner.empty()) JudasCompiled::PublishModImage(assets, id, file);
            } else loading->Add(file, scripts.at(i), assets);
        }
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
        summary = "Native Play | " + std::to_string(result.at("built").size()) + " compiled, " +
                  std::to_string(result.at("reused").size()) + " reused in " + std::to_string(elapsed) + " ms";
        if (!result.at("transient").empty())
            summary += " | Cache full";
        // CLI stdout and stderr are parsed by callers such as Editor Export.
        // Only interactive startup and toolbar requests report progress.
        if (!wait)
            std::fprintf(stderr, "[native Play] %s %s\n", summary.c_str(), result.dump().c_str());
        loading.reset();
        request.reset();
    } catch (const std::exception &exception) {
        error = exception.what();
    }
    return true;
}
} // namespace

const std::vector<JudasCompiled::Module> &JudasCompiled::projectModules() {
    static const std::vector<Module> empty;
    return Host::active ? Host::active->Registry() : empty;
}

void JudasCompiled::PrepareNativeMods(const AssetDatabase &assets) {
    std::string error;
    auto image = Begin(assets, error, true);
    if (!image || !image->Poll(assets, error, true) || !error.empty())
        throw std::runtime_error("Native mod preparation: " + error);
}

void EnableNativePlay() {
    if (localBuild())
        setenv("JUDAS_ENGINE_ROOT", PlayConfig::root, 0);
    JudasCompiled::NativeDebugger::installed = JudasCompiled::NativeDebugHook;
    Host::prepareReload = [](const AssetDatabase &assets, std::string &error) -> Host::Lease {
        return Begin(assets, error);
    };
    Host::load = [](const AssetDatabase &assets, std::string &error) -> Host::Lease {
        if (Host::active) {
            error = "Stop the current Native Play session before starting another";
            return {};
        }
        return Begin(assets, error);
    };
}

// Linked only into source-facing executables, including tools whose first
// request can be a metadata query before a world or window exists.
namespace {
struct DesktopScripts {
    DesktopScripts() {
        EnableNativePlay();
    }
} desktopScripts;
}

std::vector<ScriptDiagnostic> ScriptSystem::CheckProjectSources(const AssetDatabase &assets,
                                                              std::vector<std::string> *restoreWarnings) {
    if (restoreWarnings) restoreWarnings->clear();
    std::string error;
    auto image = Begin(assets, error);
    if (image && image->Poll(assets, error, true) && error.empty()) {
        if (restoreWarnings) *restoreWarnings = std::move(image->restoreWarnings);
        return {};
    }
    return {{0, 0, {}, "native compile/link", error}};
}
