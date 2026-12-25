#pragma once
#include <string>

class EditorDocument;
struct EditorPanelState;
bool OpenUIDocument(EditorPanelState &, const std::string &id);
void DrawUIDocumentPanel(EditorDocument &, EditorPanelState &);
bool UIWorkspacePreviewVisible(const EditorPanelState &);
bool HasUIDocumentEdits(const EditorPanelState &);
void ReviewAssetDraft(EditorPanelState &, const std::string &materialId = {});
bool GuardAssetDrafts(EditorPanelState &, bool leaving);
