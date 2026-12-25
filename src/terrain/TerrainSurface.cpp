#include "TerrainSamples.h"
#include "TerrainPairGrid.h"
#include "RuntimeWorld.h"
#include "TerrainRuntime.h"
#include <algorithm>
#include <cmath>

namespace TerrainV2 {
namespace {
// Materialise only the bounded pair. Keep both immutable asset backings
// intact and scatter only changed samples into each private overlay.
bool PairDab(const Source& a,const Source& b,glm::vec3 offset,glm::vec3 local,
             const SurfaceBrush& brush,RasterChanges& left,RasterChanges& right,std::string& error){
    if(a.samplesX>513 || a.samplesZ>513 || a.samplesX!=b.samplesX || a.samplesZ!=b.samplesZ ||
       a.chart || b.chart || !a.edits.empty() || !b.edits.empty() ||
       a.layerTextures!=b.layerTextures || a.layerColours!=b.layerColours ||
       a.layerSurfaces!=b.layerSurfaces || a.materialDetail!=b.materialDetail){
        error="Use matching planar heightfields up to 513 x 513 with the same layers and no excavation";
        return false;
    }
    auto dense=[](const Source& s){
        Source result=s;
        if(s.storage){
            result.storage.reset();
            result.heights.resize(SampleCount(s));
            result.weights.resize(SampleCount(s));
            for(size_t i=0;i<SampleCount(s);++i){
                const auto value=s.storage->Read(i);
                result.heights[i]=value.height;
                result.weights[i]=value.weights;
            }
        }
        return result;
    };
    const auto first=dense(a),second=dense(b);
    Source grid;
    if(!TerrainPair::PairGrid(first,second,offset,grid,error))return false;
    grid.chunkCells=a.chunkCells;
    grid.weights.resize(grid.heights.size());
    const bool alongX=offset.x!=0;
    const size_t stride=alongX?a.samplesX-1:(a.samplesZ-1)*grid.samplesX;
    const size_t start=offset.x<0 || offset.z<0?stride:0;
    auto index=[&](size_t i){return i%a.samplesX+(i/a.samplesX)*grid.samplesX;};
    for(size_t i=0;i<first.weights.size();++i)grid.weights[start+index(i)]=first.weights[i];
    for(size_t i=0;i<second.weights.size();++i){
        const auto j=stride-start+index(i);
        if((alongX?j%grid.samplesX==a.samplesX-1:j/grid.samplesX==a.samplesZ-1) &&
           grid.weights[j]!=second.weights[i]){
            error="Landscape paint differs along the shared edge";
            return false;
        }
        grid.weights[j]=second.weights[i];
    }
    std::vector<ChunkKey> unused;
    if(!ApplySurfaceBrush(grid,local-offset*.5f,brush,unused,error))return false;
    auto split=[&](const Source& s,size_t base,RasterChanges& changes){
        for(size_t i=0;i<s.heights.size();++i){
            auto j=base+index(i);
            if(s.heights[i]!=grid.heights[j] || s.weights[i]!=grid.weights[j])
                changes[uint32_t(i)]={grid.heights[j],grid.weights[j]};
            if(changes.size()>MaximumRasterChanges)return false;
        }
        return true;
    };
    if(!split(first,start,left) || !split(second,stride-start,right) ||
       left.size()+right.size()>MaximumRasterChanges){
        error="Paired dab exceeds 65536 changed samples";
        return false;
    }
    if(left.empty() || right.empty()){
        error="Paired dab must change both tiles. Use a single landscape instead";
        return false;
    }
    return true;
}
} // namespace
bool Runtime::Surface(glm::vec3 point, const SurfaceBrush &brush, std::string &error, Runtime* other) {
    if (!source || !Definition()) {
        error = "terrain not ready";
        return false;
    }
    if (pending) {
        error = "terrain edit pending; retry after publication";
        return false;
    }
    const auto &pose = Definition()->transform;
    if(other){
        if(other==this || other->pending || !other->source || !other->Definition() ||
           !world.IsPublished(owner) || !world.IsPublished(other->owner)){
            error="Both landscapes must be live, distinct and idle";
            return false;
        }
        const auto& peer=other->Definition()->transform;
        auto aligned=[](const auto& t){
            return t.scale==glm::vec3(1) && t.rotation.x==0 && t.rotation.y==0 && t.rotation.z==0;
        };
        if(!aligned(pose) || !aligned(peer)){
            error="Paired surface edits require axis-aligned unit-scale landscapes";
            return false;
        }
        RasterChanges a,b;
        if(!PairDab(*source,*other->source,peer.position-pose.position,point-pose.position,brush,a,b,error))
            return false;
        auto prepare=[&](Runtime& tile,const RasterChanges& changes,glm::vec3 local){
            auto next=std::make_shared<Source>(*tile.source);
            SetSamples(*next,changes);
            auto keys=brush.kind==SurfaceBrush::Kind::Paint?std::vector<ChunkKey>{}:
                Affected(*next,{Edit::Kind::Remove,local,brush.radius});
            return std::make_pair(std::move(next),std::move(keys));
        };
        auto [first,keysA]=prepare(*this,a,point-pose.position);
        auto [second,keysB]=prepare(*other,b,point-peer.position);
        if(!SubmitSurface(std::move(first),std::move(keysA),error))return false;
        try {
            if(!other->SubmitSurface(std::move(second),std::move(keysB),error)){
                FinishEdit(error);
                return false;
            }
        } catch (...) {
            FinishEdit("Paired landscape submission failed");
            throw;
        }
        partner=other;
        other->partner=this;
        return true;
    }
    glm::vec3 local;
    if (!SourcePoint(*source, glm::conjugate(pose.rotation) * (point - pose.position), local,
                     error))
        return false;
    auto applied = brush;
    if (source->chart)
        applied.height += float(source->chart->originHeight);
    auto next = std::make_shared<Source>(*source);
    std::vector<ChunkKey> dirty;
    if (!ApplySurfaceBrush(*next, local, applied, dirty, error))
        return false;
    return SubmitSurface(std::move(next),std::move(dirty),error);
}
bool Runtime::SubmitSurface(std::shared_ptr<Source> next,std::vector<ChunkKey> dirty,std::string& error){
    // Only asset-backed saves need sparse overrides. Procedural sources already
    // save all their native samples. Never accept an edit that cannot be saved.
    auto changes = raster;
    if (!baseAsset.empty()) {
        if (next->storage) changes = next->storage->Changes();
        else for (size_t i = 0; i < SampleCount(*next); ++i)
            if (HeightSample(*next, i) != HeightSample(*source, i) || WeightSample(*next, i) != WeightSample(*source, i))
                changes[uint32_t(i)] = {HeightSample(*next, i), WeightSample(*next, i)};
        if (changes.size() > MaximumRasterChanges) {
            error = "landscape exceeds 65536 persistent changed samples; split editable regions";
            return false;
        }
    }
    if (!Submit(std::move(next), std::move(dirty), error))
        return false;
    pending->raster = std::move(changes);
    return true;
}
} // namespace TerrainV2
