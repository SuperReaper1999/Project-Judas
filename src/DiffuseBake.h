#pragma once
#include <string>

class Scene;
class AssetDatabase;
struct DiffuseBakeSetup;
struct DiffuseProbe;

// With result == nullptr, validate and fingerprint the current inputs and applied
// probe only. Otherwise trace into a temporary and publish on success.
bool EvaluateDiffuseBake(const Scene&, const AssetDatabase&, const DiffuseBakeSetup&,
                         DiffuseProbe* result, std::string& signature, std::string& error);
