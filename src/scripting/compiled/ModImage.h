#pragma once
#include "ModuleHost.h"
#include <filesystem>

namespace JudasCompiled {
// Only the local authoring tool publishes code. A package supplies JudasJS,
// never native libraries, cache locations or compiler flags.
void PublishModImage(const AssetDatabase &, const std::string &id, const std::filesystem::path &file);
ModuleHost::Pinned LoadModImages(const AssetDatabase &);
void PrepareNativeMods(const AssetDatabase &);
}
