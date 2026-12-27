#pragma once
#include "PlanetStamp.h"
#include "planet/PlanetCoverage.h"
#include "terrain/TerrainPlanetVolume.h"
#include "terrain/TerrainBudget.h"
#include <stdexcept>

namespace PlanetStamp {
// A complete stroke uses one altitude measured from the first picked
// surface. The path can therefore pass under a hill and out the other side.
inline bool Excavation(EditorContext &ctx,SceneObjectId id,const std::vector<glm::dvec3> &path,
                       double radius,double depth,bool fill,std::string &error) {
    namespace Volume=TerrainV2::PlanetVolume;
    auto &doc=ctx.document;
    const auto &scene=doc.GetScene();
    const auto *root=scene.Find(id);
    if(!root || !root->planet || root->parent || root->prefabRoot || !ctx.project.IsLoaded() ||
       doc.EditInProgress() || ctx.phase!=EditorPanelPhase::Edit) {
        error="Select a planet in Edit and finish the current gesture first.";
        return false;
    }
    const auto &s=*root->planet;
    auto fail=[&](const std::string &reason){error=reason;return false;};
    try {
        if(HasBed(ctx,*root))return fail("Finish the legacy water bed before excavating this planet.");
        if(!TerrainV2::ValidatePlanetTerrains(scene,&ctx.assets,error))return false;
        const PlanetSurface surface(s);
        std::map<PlanetTileKey,SceneObjectId> existing;
        Volume::Journals prior;
        size_t owners=0;
        uint32_t latest=0;
        for(const auto &o:scene.Objects())if(o.landscape){
            ++owners;
            if(o.landscape->planet!=id)continue;
            TerrainV2::AssetPages pages;
            auto *record=ctx.assets.Find(o.landscape->asset);
            if(!record || !pages.Open(record->path,error))return false;
            const auto &metadata=pages.Index().metadata;
            const auto tile=metadata.chart->tile;
            existing.emplace(tile,o.id);
            for(const auto &e:metadata.edits)if(e.sequence){
                prior[tile].push_back(e);
                latest=std::max(latest,e.sequence);
            }
        }
        Volume::Journals additions;
        if(!Volume::Plan(surface,path,radius,depth,fill ? TerrainV2::Edit::Kind::Add :
                          TerrainV2::Edit::Kind::Remove,latest,additions,error))return false;
        for(const auto &[key,_]:additions)
            if(!existing.count(key))++owners;
        if(owners>TerrainV2::MaxActiveOwners)
            return fail("This cut needs "+std::to_string(owners)+" live terrain patches. A scene can keep "+
                        std::to_string(TerrainV2::MaxActiveOwners)+" active. Shorten the stroke or reduce its radius.");

        Scene candidate=scene;
        std::map<SceneObjectId,TerrainV2::Source> prepared;
        std::vector<PlanetTerrainCutout> cuts;
        for(const auto &[key,owner]:existing)
            if(!additions.count(key)){
                TerrainV2::AssetPages pages;
                auto *a=ctx.assets.Find(scene.Find(owner)->landscape->asset);
                unsigned level;
                if(!a || !pages.Open(a->path,error) ||
                   !TerrainV2::PlanetTerrainBoundaryLevel(s,pages.Index().metadata,level,error))return false;
                cuts.push_back({key,level});
            }
        for(const auto &[tile,dabs]:additions) {
            TerrainV2::Source source;
            SceneObject *o=nullptr;
            if(auto found=existing.find(tile);found!=existing.end()){
                o=candidate.Find(found->second);
                auto *record=ctx.assets.Find(o->landscape->asset);
                TerrainV2::AssetPages pages;
                if(!record || !pages.Open(record->path,error) || !pages.ReadAll(source,error))return false;
                if(!Volume::Shared(source))
                    return fail("This patch has independent local detail. Keep the excavation clear or use its local volume brush.");
            }else{
                if(!Volume::NewPatch(surface,tile,source,error))return false;
                o=&candidate.CreateObject("Cave ground "+std::to_string(tile.face)+" / "+
                                          std::to_string(tile.x)+", "+std::to_string(tile.y));
                o->transform=TerrainV2::PlanetTerrainPlacement(s,*source.chart,scene.Settings().worldOrigin);
                o->landscape=SceneLandscapeSettings{"",id};
                o->body.emplace();
                o->body->friction=.75f; o->body->restitution=0;
                o->render.emplace();
                o->render->color=glm::vec3(1);
            }
            source.edits.insert(source.edits.end(),dabs.begin(),dabs.end());
            unsigned level;
            if(!TerrainV2::Validate(source,error) ||
               !TerrainV2::ValidatePlanetBinding(*o,source,root,scene.Settings().worldOrigin,error) ||
               !TerrainV2::PlanetTerrainBoundaryLevel(s,source,level,error))return false;
            cuts.push_back({tile,level});
            prior[tile].insert(prior[tile].end(),dabs.begin(),dabs.end());
            prepared.emplace(o->id,std::move(source));
        }
        // Admission before the first cook. As with other terrain revisions,
        // an I/O failure can leave an unreferenced asset but never half a cut.
        std::vector<PlanetTileKey> pins;
        if(!Volume::Complete(s,prior,error) || !PreparePlanetCoverage(surface,cuts,pins,error))return false;
        for(const auto &[owner,source]:prepared) {
            TerrainRevision::Products products;
            if(!TerrainRevision::Cook(source,ctx,products,"excavation-",error))return false;
            for(const auto &e:source.edits)
                products.bounds.y=std::max(products.bounds.y,float(std::abs(e.point.y-source.chart->originHeight)+e.radius+1));
            TerrainRevision::Install(candidate.Find(owner),products);
        }
        if(!TerrainV2::ValidatePlanetTerrains(candidate,&ctx.assets,error))return false;
        doc.BeginEdit();
        doc.GetScene()=std::move(candidate);
        doc.CommitEdit();
        error=doc.ValidationError();
        return error.empty();
    }catch(const std::exception &e){
        if(doc.EditInProgress())doc.CancelEdit();
        return fail(e.what());
    }
}
} // namespace PlanetStamp
