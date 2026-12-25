#pragma once

#include "EditorVisuals.h"
#include <vector>

struct SceneObject;
struct ComponentEditor;
struct EditorPanelState;
class EditorDocument;

namespace InspectorComponents {
EditorVisuals::Icon ComponentIcon(const char *name);
const char *ComponentTitle(const ComponentEditor &, const SceneObject &);
const char *ComponentPurpose(const char *name);
bool ComponentMatches(const ComponentEditor &, const SceneObject &, const char *query, const char *task = "");
const ComponentEditor *FindSettings(const SceneObject &, EditorPanelState &, const std::vector<const ComponentEditor *> &);
void AddComponent(EditorDocument &, EditorPanelState &, const ComponentEditor &);
void DrawAddComponentMenu(EditorDocument &, const SceneObject &, EditorPanelState &);
} // namespace InspectorComponents
