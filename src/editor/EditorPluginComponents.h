#pragma once
#include "JudasEditorPlugin.h"
#include <string>

class EditorDocument;
class Scene;
struct EditorContext;
struct SceneObject;
struct AssetRecord;

namespace PluginComponents {
const char *Blocker(const EditorContext &);
JudasComponentView Describe(const SceneObject &, const Scene &);
bool LocalReceipt(const EditorContext &, const std::string &, std::string &);
bool AssetReceipt(const EditorContext &, const std::string &, uint32_t kind, std::string &receipt);
uint32_t AssetKind(const AssetRecord *);
std::string Stage(EditorDocument &, SceneObject &, const JudasComponentEdit &, const EditorContext &,
                  std::string &receipt);
}
