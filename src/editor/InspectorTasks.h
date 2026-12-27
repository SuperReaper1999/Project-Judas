#pragma once

struct EditorPanelState;
struct EditorRequests;
struct SceneObject;
class EditorDocument;

void DrawSelectionFields(EditorDocument &, EditorPanelState &);
void DrawInspectorTasks(const SceneObject &, EditorPanelState &, EditorRequests &, bool geographic);
void DrawGravityHelp(const SceneObject &, const EditorPanelState &, EditorRequests &);
bool InspectBoundUI(const SceneObject &, EditorPanelState &);
const char *InspectorClipboardKey(const char *component);
