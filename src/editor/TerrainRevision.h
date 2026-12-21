#pragma once
#include "EditorContext.h"
#include "Project.h"
#include "AssetDatabase.h"
#include "Scene.h"
#include "authoring/AuthoringDocument.h"
#include "terrain/TerrainCook.h"
#include "terrain/TerrainSource.h"
#include <filesystem>
#include <algorithm>

namespace TerrainRevision {
namespace fs=std::filesystem;
struct Products {
    std::string terrain=MintAssetId(), mesh=MintAssetId(), texture=MintAssetId();
    glm::vec3 bounds{};
};
inline bool Cook(const TerrainV2::Source& source,EditorContext& c,Products& products,
                 const std::string& prefix,std::string& error){
    auto heights=std::minmax_element(source.heights.begin(),source.heights.end());
    products.bounds={(source.samplesX-1)*source.spacing*.5f,
                     std::max(std::abs(*heights.first),std::abs(*heights.second))+1,
                     (source.samplesZ-1)*source.spacing*.5f};
    auto root=fs::path(c.project.RootDir());
    auto stem=prefix+products.terrain;
    auto input=root/"Authoring"/(stem+".judasterrain2");
    auto folder=fs::path(c.project.AssetsDir())/"Terrain"/products.terrain;
    auto output=folder/(stem+".judasmodel");
    if(!ValidateTerrainWritePath(input.string(),error) ||
       !ValidateTerrainWritePath(output.string(),error))return false;
    if(!PublishAuthoringOutputs(input.parent_path().string(),
            {{input.string(),TerrainV2::Serialize(source),{},false}},error))return false;
    std::string name="terrain",mode="v2-native",in=input.string(),out=output.string();
    char* args[]={name.data(),mode.data(),in.data(),out.data()};
    if(TerrainV2AuthorCommand(4,args)!=0){
        error="Terrain cook failed. Original landscape retained.";return false;
    }
    auto meta=[&](const char* extension,const std::string& id,AssetType type){
        auto file=output;
        file.replace_extension(extension);
        return AssetDatabase::WriteMeta(file.string()+".judasmeta",id,type,
                                        input.lexically_relative(root).generic_string(),error);
    };
    if(!meta(".judasmodel",products.mesh,AssetType::Mesh) ||
       !meta(".preview.tga",products.texture,AssetType::Texture) ||
       !meta(".judasterrain",products.terrain,AssetType::Terrain))return false;
    c.assets.Scan(c.project.RootDir(),c.project.AssetsDir());
    for(auto& id:{products.mesh,products.texture,products.terrain}){
        auto record=c.assets.Find(id);
        if(!record || record->missing){error="Landscape not registered.";return false;}
    }
    return true;
}
inline void Install(SceneObject* terrain,const Products& products){
    terrain->landscape->asset=products.terrain;
    terrain->body->halfExtents=products.bounds;
    terrain->render->halfExtents=products.bounds;
    terrain->render->shape=SceneShape::Mesh;
    terrain->render->meshAsset=products.mesh;
    terrain->render->textureAsset=products.texture;
}
}
