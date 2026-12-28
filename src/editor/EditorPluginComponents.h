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
uint32_t AssetKind(const AssetRecord *);
std::string Stage(EditorDocument &, SceneObject &, const JudasComponentEdit &, const EditorContext &,
                  std::string &receipt);
}
