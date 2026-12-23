#pragma once
#include <string>

class EditorDocument;
struct EditorPanelState;
bool OpenUIDocument(EditorPanelState &, const std::string &id);
void DrawUIDocumentPanel(EditorDocument &, EditorPanelState &);
bool UIWorkspacePreviewVisible(const EditorPanelState &);
bool GuardAssetDrafts(EditorPanelState &, bool leaving);
