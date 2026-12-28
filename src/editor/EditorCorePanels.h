#pragma once
#include <functional>
class EditorPluginSet;
class EditorDocument;
struct EditorPanelState;
struct EditorRequests;
void DrawInspectorWithTools(EditorDocument &, EditorPanelState &, EditorRequests *, const std::function<void()> &);
class EditorPanelRegistry;
struct EditorCorePanelServices;
void RegisterEditorCorePanels(EditorPanelRegistry &, EditorPluginSet &);
