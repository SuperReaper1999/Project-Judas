#include "../road/RoadGrading.h"
#include "../road/RoadDeckClearance.h"
#include "TerrainSamples.h"
#include "TerrainPairGrid.h"
#include "RuntimeWorld.h"
#include "TerrainRuntime.h"
#include <algorithm>
#include <cmath>

namespace TerrainV2 {
namespace {
Source DenseGrid(const Source& s){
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
}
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
    const auto first=DenseGrid(a),second=DenseGrid(b);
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
        return SubmitPair(*other,std::move(first),std::move(keysA),std::move(second),std::move(keysB),error);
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
bool Runtime::SubmitPair(Runtime& other,std::shared_ptr<Source> first,std::vector<ChunkKey> keysA,
                         std::shared_ptr<Source> second,std::vector<ChunkKey> keysB,std::string& error){
    if(!SubmitSurface(std::move(first),std::move(keysA),error))return false;
    try {
        if(!other.SubmitSurface(std::move(second),std::move(keysB),error)){
            FinishEdit(error);
            return false;
        }
    } catch (...) {
        FinishEdit("Paired landscape submission failed");
        throw;
    }
    partner=&other;
    other.partner=this;
    return true;
}

// Resolve the grade in a private dense copy. Only sparse deltas go back
// into asset-backed sources. The normal surface jobs own LOD, nav and cooks.
bool Runtime::GradeBed(const RoadSpline::Bend& bend,const RoadSpline::Profile& profile,
                       glm::vec3 origin,Runtime* peer,float shoulder,float clearance,std::string& error){
    auto eligible=[](const Runtime& tile){
        const auto* d=tile.Definition();
        const auto& s=tile.source;
        return s && d && !tile.pending && tile.world.IsPublished(tile.owner) && d->body &&
            d->body->enabled && !d->body->sensor && d->transform.rotation==glm::quat(1,0,0,0) &&
            !s->chart && s->edits.empty() && s->samplesX<=129 && s->samplesZ<=129 &&
            size_t(s->ChunksX())*s->ChunksZ()<=64;
    };
    if(!eligible(*this) || (peer && !eligible(*peer))){
        error="Grade requires idle, upright planar tiles up to 129 x 129 and 64 chunks each without excavation";
        return false;
    }
    const auto base=Definition()->transform.position;
    const auto offset=peer?peer->Definition()->transform.position-base:glm::vec3(0);
    auto a=DenseGrid(*source);
    auto b=peer?DenseGrid(*peer->source):Source{};
    if(bend.rows.empty()){
        // Runtime junctions already contain the full contact footprint.
        if(!RoadSpline::GradeLevelDeck(a,bend.surface,origin-base,shoulder,clearance,error))return false;
    }else{
        RoadSpline::Bend local;
        local.rows=bend.rows;
        const glm::vec2 half=glm::vec2(a.samplesX-1,a.samplesZ-1)*(.5f*a.spacing);
        const glm::vec2 delta(offset.x,offset.z);
        const auto margin=profile.width*.5f+a.spacing+shoulder;
        for(auto& row:local.rows){
            row.center+=origin-base;
            const glm::vec2 point(row.center.x,row.center.z);
            if(glm::any(glm::greaterThan(glm::abs(point-delta*.5f)+margin,half+glm::abs(delta)*.5f))){
                error="Keep the entire road and shoulder inside the selected landscape bounds";
                return false;
            }
        }
        RoadSpline::Earthworks stats;
        Source merged;
        if(peer && !TerrainPair::PairGrid(a,b,offset,merged,error))return false;
        auto& grid=peer?merged:a;
        const auto halfOffset=offset*.5f;
        for(auto& row:local.rows)row.center-=halfOffset;
        if(!RoadSpline::Grade(grid,local,profile,shoulder,clearance,stats,error))return false;
        const bool shaped=std::any_of(local.rows.begin(),local.rows.end(),[&](const auto& row){
            return row.right.y!=0 || row.center.y!=local.rows.front().center.y;
        });
        if(shaped && !RoadSpline::ClearDeck(grid,bend,origin-base-halfOffset,clearance,error))return false;
        if(peer && !TerrainPair::Split(a,b,offset,merged,error))return false;
    }

    auto prepare=[](const Source& original,const Source& graded){
        RasterChanges changes;
        std::set<ChunkKey> dirty;
        for(size_t i=0;i<graded.heights.size();++i){
            if(graded.heights[i]==HeightSample(original,i))continue;
            changes[uint32_t(i)]={graded.heights[i],WeightSample(original,i)};
            const glm::vec3 point{float(i%original.samplesX)-(original.samplesX-1)*.5f,0,
                                  float(i/original.samplesX)-(original.samplesZ-1)*.5f};
            for(auto key:Affected(original,{Edit::Kind::Remove,point*original.spacing,0}))
                dirty.insert(key);
        }
        auto next=std::make_shared<Source>(original);
        SetSamples(*next,changes);
        return std::make_pair(std::move(next),std::vector<ChunkKey>(dirty.begin(),dirty.end()));
    };
    auto [first,keysA]=prepare(*source,a);
    if(peer){
        auto [second,keysB]=prepare(*peer->source,b);
        if(!SubmitPair(*peer,std::move(first),std::move(keysA),std::move(second),std::move(keysB),error))return false;
    }else if(!SubmitSurface(std::move(first),std::move(keysA),error))return false;
    Wait();
    error=status.error;
    return error.empty();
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
