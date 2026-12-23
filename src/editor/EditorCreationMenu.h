#pragma once
#include "Scene.h"
#include "EditorAction.h"

struct EditorPanelState;
struct EditorRequests;
class EditorDocument;
class AssetDatabase;
SceneObjectId CreateEditorSpriteFromImage(EditorDocument&,const AssetDatabase&,const std::string& image,
                                         glm::vec3 position,SceneObjectId parent,std::string& error);

const std::vector<EditorAction> &EditorCreationActions();
std::string CreationBlocker(const EditorPanelState &, const EditorAction &, SceneObjectId parent = kInvalidSceneObjectId);
bool RequestEditorCreation(EditorPanelState &, EditorRequests &, const std::string &id,
                           SceneObjectId parent = kInvalidSceneObjectId);

bool OpenAssetTools(EditorPanelState &, bool details);

// Shared by the main Create menu and hierarchy context menus.
void DrawEditorCreationItems(EditorPanelState&, EditorRequests&,
                             SceneObjectId parent = kInvalidSceneObjectId);
// Call inside the hierarchy/list window; existing row context menus take priority.
void DrawHierarchyCreationPopup(EditorPanelState&, EditorRequests&);
class Project;
SceneObjectId CreateEditorPlanarPrimitive(EditorDocument&,const Project&,AssetDatabase&,
    const std::string& kind,glm::vec3 position,SceneObjectId parent,std::string& error);
