#pragma once
#include "Scene.h"
class EditorDocument;
class Project;
class AssetDatabase;

// Reusable OBJ visuals paired with independent native rigid-body dimensions.
SceneObjectId CreateEditorPrimitive(EditorDocument&,const Project&,AssetDatabase&,
    const std::string& kind,glm::vec3 position,SceneObjectId parent,std::string& error);
