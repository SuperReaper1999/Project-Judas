#pragma once
#include <memory>
#include <string>

class AssetDatabase;

namespace JudasCompiled {
// Exported games provide a fixed projectModules() at link time. A source
// editor can instead install a loader and pin one immutable image for the
// entire Play session, including replacement worlds on load and scene change.
struct ModuleHost {
    virtual ~ModuleHost() = default;
    // False means still building. Completion carries either a verified
    // image or a diagnostic. Tool calls outside Play wait for the result.
    virtual bool Poll(const AssetDatabase &, std::string &error, bool wait) = 0;
    std::string summary;
    using Lease = std::unique_ptr<ModuleHost>;
    using Loader = Lease (*)(const AssetDatabase &, std::string &error);
    static inline Loader load = nullptr;
    static inline thread_local ModuleHost *active = nullptr;

    // Authoring inspections may need a module before the first Play. Never
    // swap the code backing active closures to perform an inspection.
    static bool ForMetadata(const AssetDatabase &assets, Lease &lease, std::string &error) {
        if (!load || active)
            return true;
        lease = load(assets, error);
        if (!lease || !lease->Poll(assets, error, true) || !error.empty())
            return false;
        active = lease.get();
        return true;
    }
};
} // namespace JudasCompiled
