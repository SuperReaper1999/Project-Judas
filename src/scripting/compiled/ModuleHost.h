#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

class AssetDatabase;

namespace JudasCompiled {
struct Module;
// Exported games provide a fixed projectModules() at link time. Source tools
// can pin one immutable image for the session, including replacement worlds
// on load and scene change.
struct ModuleHost {
    virtual ~ModuleHost() = default;
    // False means still building. Completion carries either a verified
    // image or a diagnostic. Tool calls outside Play wait for the result.
    virtual bool Poll(const AssetDatabase &, std::string &error, bool wait) = 0;
    // Each live world pins the code behind its closures. Publishing a reload
    // changes which image the next scene acquires, never another live stack.
    using Pinned = std::shared_ptr<const std::vector<Module>>;
    Pinned image;
    const std::vector<Module> &Registry() const { return *image; }
    std::string summary;
    // Source advice follows this exact image. Only full-world authoring
    // surfaces display it. Nothing is added to the player's script registry.
    std::vector<std::string> restoreWarnings;
    using Lease = std::unique_ptr<ModuleHost>;
    using Loader = Lease (*)(const AssetDatabase &, std::string &error);
    using Progress = std::function<bool(const std::string &)>;
    static inline Loader load = nullptr;
    static inline Loader prepareReload = nullptr;
    static inline thread_local ModuleHost *active = nullptr;

    // Embedders that construct a ScriptSystem without an Application or
    // editor session own an independent image until that system shuts down.
    static bool Open(const AssetDatabase &assets, Lease &lease, std::string &error,
                     const Progress &progress = {}) {
        lease = load(assets, error);
        if (!lease)
            return false;
        if (!progress)
            return lease->Poll(assets, error, true) && error.empty();
        do {
            if (!progress(lease->summary)) {
                error = "JudasJS compilation cancelled";
                lease.reset();
                return false;
            }
        } while (!lease->Poll(assets, error, false));
        return error.empty();
    }

    // Pin code across world replacements. A nested metadata query uses the
    // same immutable registry without swapping code under active closures.
    static bool Acquire(const AssetDatabase &assets, Lease &lease, std::string &error,
                        const Progress &progress = {}) {
        if (!load || active)
            return true;
        if (!Open(assets, lease, error, progress))
            return false;
        active = lease.get();
        return true;
    }
};
} // namespace JudasCompiled
