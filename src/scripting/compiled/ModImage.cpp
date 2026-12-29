#include "ModImage.h"
#include "AssetDatabase.h"
#include "BuildIdentity.h"
#include "PlatformServices.h"
#include "SceneFingerprint.h"
#include "Values.h"
#include "modding/ContentStorage.h"
#include "../../../third_party/nlohmann/json.hpp"
#include <dlfcn.h>
#include <fcntl.h>
#include <fstream>
#include <sys/file.h>
#include <unistd.h>
#include <sys/stat.h>
#include <stdexcept>

namespace JudasCompiled {
namespace {
namespace fs = std::filesystem;
constexpr size_t imageLimit = 64u << 20;

std::string directory() {
    std::string error;
    auto user = PlatformUserDataDirectory(error);
    if (user.empty()) throw std::runtime_error(error);
    auto root = fs::path(user) / "judas" / "native-modules";
    ContentStorage store(root.string());
    if (!store.Open(error)) throw std::runtime_error(error);
    struct stat info {};
    if (lstat(root.c_str(), &info) || !S_ISDIR(info.st_mode) ||
        info.st_uid != geteuid() || (info.st_mode & 0077))
        throw std::runtime_error("Expected private, user-owned native module directory");
    return root.string();
}

// ModCatalog comes from the resolved session after package, trust, dependency
// and contract checks. Include all selected payload hashes, not just this file.
std::string key(const AssetDatabase &assets, const AssetRecord &record, const std::string &source) {
    const auto catalog = nlohmann::json::parse(assets.ModCatalog());
    for (const auto &mod : catalog.at("active")) {
        if (mod.at("id") == record.owner && mod.at("executable") == true && record.readOnly &&
            !record.owner.empty() && record.type == AssetType::Script) {
            const auto &build = GetBuildIdentity();
            return SceneFingerprintSha256(nlohmann::json::array({"native-mod-v1",build.buildId,
                build.compiler,build.compilerVersion,build.architecture,build.configuration,
                catalog,record.id,record.relativePath,SceneFingerprintSha256(source)}).dump());
        }
    }
    throw std::runtime_error("No active executable provider for " + record.relativePath);
}

std::string readSource(const AssetRecord &record) {
    std::string source, error;
    if (!ReadRegularContentFile(record.path, source, 1024*1024, error))
        throw std::runtime_error(record.relativePath + ": " + error);
    return source;
}

// Hold a shared lease through dlclose. The dynamic loader and the digest
// reader use the very same inode even if its directory entry is replaced.
// Keep each descriptor live so its /proc name cannot alias a later module.
struct PrivateImage {
    int fd;
    explicit PrivateImage(const std::string &path)
        : fd(open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)) {}
    PrivateImage(const PrivateImage &) = delete;
    ~PrivateImage() { if (fd >= 0) close(fd); }
    bool valid() const {
        struct stat info {};
        return fd >= 0 && !fstat(fd, &info) && S_ISREG(info.st_mode) && info.st_nlink == 1 &&
               info.st_uid == geteuid() && !(info.st_mode & 0077) &&
               info.st_size > 0 && size_t(info.st_size) <= imageLimit && !flock(fd, LOCK_SH | LOCK_NB);
    }
    std::string path() const { return "/proc/self/fd/" + std::to_string(fd); }
};

struct Loaded {
    std::vector<std::unique_ptr<PrivateImage>> leases;
    std::vector<std::shared_ptr<void>> handles;
    std::vector<Module> modules;

    void add(const AssetDatabase &assets, const AssetRecord &record) {
        auto source = readSource(record);
        auto name = key(assets, record, source);
        ContentStorage store(directory());
        std::string error, receipt, digest;
        auto lease = std::make_unique<PrivateImage>(store.Path(name + ".so"));
        if (!lease->valid() || !store.Read(name + ".sha256", receipt, 128, error))
            throw std::runtime_error("Missing native module or receipt for " + record.relativePath +
                                     ". Run matching judas_mod prepare-native on game.judasproj");
        // Reject old receipts and incompatible SDKs before mapping any code.
        if (receipt.size() != 128 || receipt.compare(0, 64, JUDAS_MOD_ABI) != 0)
            throw std::runtime_error("Native mod ABI mismatch for " + record.relativePath +
                                     ". Run matching judas_mod prepare-native on game.judasproj");
        if (!SceneFingerprintSha256File(lease->path(), digest, error) ||
            receipt.substr(64) != SceneFingerprintSha256(name + JUDAS_MOD_ABI + digest))
            throw std::runtime_error("Missing or changed native module for " + record.relativePath +
                                     ". Run matching judas_mod prepare-native on game.judasproj");
        leases.push_back(std::move(lease));
        void *handle = dlopen(leases.back()->path().c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!handle) throw std::runtime_error(record.relativePath + ": " + dlerror());
        handles.emplace_back(handle, [](void *p) { dlclose(p); });
        auto fill = reinterpret_cast<void (*)(Module *)>(dlsym(handle, "judasMod_" JUDAS_MOD_ABI));
        if (!fill) throw std::runtime_error("Native mod ABI entry mismatch: " + record.relativePath);
        Module module{};
        fill(&module);
        if (!module.link || module.id != record.id || module.path != record.relativePath ||
            module.source != source) throw std::runtime_error("Native mod mismatch: " + record.relativePath);
        for (auto dependency : module.imports)
            if (dependency != "judas" && !assets.ModuleImportAllowed(record.relativePath, std::string(dependency)))
                throw std::runtime_error("Disallowed native mod import: " + std::string(dependency));
        modules.push_back(std::move(module));
    }
};
}

void PublishModImage(const AssetDatabase &assets, const std::string &id, const fs::path &file) {
    const auto *record = assets.Find(id);
    if (!record) throw std::runtime_error("Missing mod asset " + id);
    auto name = key(assets, *record, readSource(*record));
    ContentStorage store(directory());
    auto length = fs::file_size(file);
    if (!length || length > imageLimit) throw std::runtime_error("Native mod image exceeds 64 MiB");
    std::ifstream stream(file, std::ios::binary);
    std::string bytes{std::istreambuf_iterator<char>(stream), {}}, error;
    if (!stream || bytes.size()!=length) throw std::runtime_error("Cannot read compiled mod " + id);
    const auto receipt = JUDAS_MOD_ABI + SceneFingerprintSha256(name + JUDAS_MOD_ABI + SceneFingerprintSha256(bytes));
    if (!store.Publish(name + ".so", bytes, error) || !store.Publish(name + ".sha256", receipt, error))
        throw std::runtime_error("Cannot publish native mod " + id + ": " + error);
}

ModuleHost::Pinned LoadModImages(const AssetDatabase &assets) {
    if (assets.ModCatalog().empty()) return {};
    auto loaded = std::make_shared<Loaded>();
    for (const auto &[id,record] : assets.Records()) {
        if (record.type != AssetType::Script || record.owner.empty() ||
            assets.FindByRelativePath(record.relativePath)!=&record) continue;
        loaded->add(assets,record);
    }
    if (loaded->modules.empty()) return {};
    for (const auto &module : projectModules()) {
        const auto *record = assets.Find(std::string(module.id));
        if (record && !record->owner.empty()) continue; // replaced by the selected provider
        loaded->modules.push_back(module);
    }
    return ModuleHost::Pinned(loaded, &loaded->modules);
}
}
