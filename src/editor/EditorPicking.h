#pragma once

#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <string>

#include "MeshData.h"
#include "Scene.h"
#include "TextureData.h"
#include "Visibility.h"
#include <set>

class AssetDatabase;
class ResourceManager;
class RuntimeWorld;

// A borrowed presentation sample, valid for the current Scene frame only.
// Keep selection in document IDs, even when Play has created other entities.
struct EditorPickPresentation {
    const RuntimeWorld& world;
    float alpha;
    const SceneObject* Object(SceneObjectId id) const;
};

struct EditorPickHit {
    SceneObjectId id = kInvalidSceneObjectId;
    float distance = std::numeric_limits<float>::infinity();
    bool visual = false;
};

// Editor-only CPU picking of the same flattened authoring geometry submitted
// by DrawAuthoredScene. Decode meshes on demand for a click or a new
// selection. No renderer readback or physics query is involved.
class EditorScenePicker {
public:
    EditorPickHit Pick(const Scene& authored, glm::vec3 origin, glm::vec3 direction,
                       const AssetDatabase* assets = nullptr,
                       const ResourceManager* resources = nullptr,
                       std::string* error = nullptr,const std::set<SceneObjectId>* excluded=nullptr,
                       const EditorPickPresentation* live = nullptr);
    std::vector<EditorPickHit> PickAll(const Scene&,glm::vec3 origin,glm::vec3 direction,
                                     const AssetDatabase*,const ResourceManager*,std::string* error=nullptr,
                                     const EditorPickPresentation* live = nullptr);
    void Clear();
    VisualBounds SelectionBounds(const SceneObject&, const AssetDatabase&, bool single,
                                 const std::vector<glm::mat4>* skin = nullptr);
    void SetDraftMesh(const std::string& id,std::shared_ptr<const MeshData> mesh){m_draftId=id;m_draft=std::move(mesh); }

private:
    std::string m_draftId;std::shared_ptr<const MeshData> m_draft;
    struct CachedMesh {
        std::string path;
        std::filesystem::file_time_type modified{};
        std::uintmax_t bytes = 0;
        std::shared_ptr<MeshData> mesh;
        std::vector<bool> mirroredParts;
        std::vector<glm::mat4> restSkin;
        VisualBounds bounds;
        std::vector<VisualBounds> jointBounds;
        VisualBounds PosedBounds(const std::vector<glm::mat4>* skin) const;
    };
    const MeshData* AssetMesh(const std::string& id, bool collision, const AssetDatabase* assets);
    std::map<std::string, CachedMesh> m_meshes;
    struct CachedImage {std::string path;std::filesystem::file_time_type modified{};std::uintmax_t bytes=0;TextureData data;};
    std::map<std::string,CachedImage> m_images;
    const TextureData* AssetImage(const std::string&,const AssetDatabase*,std::string* error);
};
