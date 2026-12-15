#pragma once

#include "AssetDatabase.h"
#include <filesystem>
#include <stdexcept>

#ifdef JUDAS_COMPILED_OBJECTS
#include "scripting/compiled/ModuleHost.h"
#include "scripting/compiled/Values.h"

namespace JudasCompiled {
const std::vector<Module> &bindingProbes();
}
#endif

// These are internal engine probes, deliberately using the raw dispatcher
// which compiled games cannot import. Both runtimes read identical sources.
// The native probe registry is linked only into the two ownership tests.
struct BindingProbePair {
    AssetDatabase assets;
    AssetRecord owner, foreign;

#ifdef JUDAS_COMPILED_OBJECTS
    struct Image final : JudasCompiled::ModuleHost {
        bool Poll(const AssetDatabase &, std::string &, bool) override { return true; }
        ~Image() override { if (active == this) active = nullptr; }
    } probes;
#endif

    BindingProbePair(const BindingProbePair &) = delete;
    BindingProbePair &operator=(const BindingProbePair &) = delete;
    BindingProbePair(const std::filesystem::path &root, const std::string &prefix) {
        namespace fs = std::filesystem;
        const auto input = fs::path(__FILE__).parent_path() / "fixtures/bindings";
        const auto folder = root / "Assets";
        fs::create_directories(folder);
        const auto first = prefix + "owner.js", second = prefix + "foreign.js";
        for (const auto &file : {first, second})
            fs::copy_file(input / file, folder / file);
        assets.Scan(root.string(), folder.string());
        std::string error;
        if (!assets.Track((folder / first).string(), owner, error) ||
            !assets.Track((folder / second).string(), foreign, error))
            throw std::runtime_error("Cannot register ownership probes: " + error);
#ifdef JUDAS_COMPILED_OBJECTS
        using namespace JudasCompiled;
        if (ModuleHost::active) throw std::runtime_error("Unexpected active module image");
        auto registry = std::make_shared<std::vector<Module>>();
        // The registry borrows each id from this pair for its whole lifetime.
        for (auto module : bindingProbes()) {
            if (module.path == owner.relativePath) module.id = owner.id;
            else if (module.path == foreign.relativePath) module.id = foreign.id;
            else continue;
            registry->push_back(module);
        }
        if (registry->size() != 2) throw std::runtime_error("Missing binding probe");
        probes.image = registry;
        ModuleHost::active = &probes;
#endif
    }
};
