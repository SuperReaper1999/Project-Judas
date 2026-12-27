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
       a.chart || b.chart || !a.edits.empty() || !b.edits.empty()){
        error="Use matching planar heightfields up to 513 x 513 without excavation";
        return false;
    }
    const auto first=DenseGrid(a),second=DenseGrid(b);
    Source grid;
    if(!TerrainPair::PairGrid(first,second,offset,grid,error,true))return false;
    grid.chunkCells=a.chunkCells;
    const bool alongX=offset.x!=0;
    const size_t stride=alongX?a.samplesX-1:(a.samplesZ-1)*grid.samplesX;
    const size_t start=offset.x<0 || offset.z<0?stride:0;
    auto index=[&](size_t i){return i%a.samplesX+(i/a.samplesX)*grid.samplesX;};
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
    std::vector<SurfaceEdit> edits;
    edits.push_back({this, std::move(first), std::move(keysA)});
    edits.push_back({&other, std::move(second), std::move(keysB)});
    return SubmitGroup(edits, error);
}

bool Runtime::SubmitGroup(std::vector<SurfaceEdit> &edits, std::string &error) {
    auto members = std::make_shared<SurfaceGroup>();
    members->reserve(edits.size());
    if (edits.empty() || !edits.front().tile->Definition()) {
        error = "Missing connected terrain anchor";
        return false;
    }
    const auto origin = edits.front().tile->Definition()->transform.position;
    for (const auto &edit : edits) {
        auto *tile = edit.tile;
        const auto *d = tile->Definition();
        if (!d || !d->body || tile->pending || !world.IsPublished(tile->owner)) {
            error = "Connected terrain must be live and idle";
            return false;
        }
        if (edit.next && !tile->ValidateSubmission(*edit.next, error)) return false;
        members->push_back({tile, d->transform.position - origin, d->body->enabled});
    }
    size_t submitted = 0;
    auto unwind = [&] {
        while (submitted) edits[--submitted].tile->FinishEdit(error);
    };
    try {
        for (auto &edit : edits) {
            auto *tile = edit.tile;
            if (!edit.next) {
                // A saturated paint layer, for example, may not need a new revision.
                // Lock its old samples against competing edits for this transaction.
                tile->pending = std::make_shared<Work>();
                tile->status.busy = true;
                tile->status.error.clear();
            } else if (!tile->SubmitSurface(std::move(edit.next), std::move(edit.dirty), error)) {
                unwind();
                return false;
            }
            ++submitted;
        }
    } catch (...) {
        error = "Connected terrain submission failed";
        unwind();
        throw;
    }
    for (const auto &member : *members) member.tile->group = members;
    error.clear();
    return true;
}

// A dab covers a disc on the hit owner's lattice. Discover just the intersected
// cells, including diagonal owners at a four-way seam. A complete disc is
// required: an unloaded neighbour must not turn into an unobserved one-sided edit.
bool Runtime::ConnectedSurface(glm::vec3 point, const SurfaceBrush &brush,
                               const std::vector<Runtime *> &candidates, std::string &error,
                               bool &busy) try {
    auto refuse = [&](const char *why) { error = why; return false; };
    const auto *seed = Definition();
    if (!seed || !source || source->chart || !world.IsPublished(owner))
        return refuse("Connected brush requires a live planar terrain hit");
    const auto &base = *source;
    const auto origin = seed->transform.position;
    const auto local = point - origin;
    const auto spacing = base.spacing;
    const glm::ivec2 cells(base.samplesX - 1, base.samplesZ - 1);
    const glm::vec2 span = glm::vec2(cells) * spacing;
    const glm::vec2 centre(local.x, local.z);
    if (!std::isfinite(local.x + local.y + local.z) || !std::isfinite(brush.radius) ||
        brush.radius < spacing || brush.radius > 128 ||
        glm::any(glm::greaterThan(glm::abs(centre), span * .5f)))
        return refuse("Connected brush requires a point on its owner and a valid radius");

    // Short-lived 4-cell-aligned scratch grid for ApplySurfaceBrush. Two samples
    // of padding cover rounding and the complete 3 x 3 smoothing stencil.
    const int half = 2 * int(std::ceil((brush.radius / spacing + 2) / 2));
    const int side = 2 * half + 1;
    if (size_t(side) * side > 2 * MaximumRasterChanges)
        return refuse("Connected brush exceeds the 131072-sample working window");
    // Address from sample (0, 0), since a valid grid can have an odd cell count.
    const glm::ivec2 middle(glm::round((centre + span * .5f) / spacing));
    const glm::vec2 relative = centre - (glm::vec2(middle) * spacing - span * .5f);
    const glm::ivec2 first = middle - half;
    auto intersects = [&](glm::vec2 offset, glm::vec2 size) {
        const auto gap = glm::max(glm::abs(centre - offset) - size * .5f, glm::vec2(0));
        return glm::length(gap) < brush.radius;
    };
    using Cell = std::pair<int, int>;
    std::set<Cell> required;
    const glm::ivec2 range(glm::ceil(glm::vec2(brush.radius) / span));
    for (int z = -range.y; z <= range.y; ++z)
        for (int x = -range.x; x <= range.x; ++x)
            if (intersects(glm::vec2(x, z) * span, span))
                required.emplace(x, z);

    struct Patch {
        Runtime *tile;
        glm::ivec2 start;
    };
    std::vector<Patch> patches;
    std::vector<bool> present(size_t(side) * side, false);
    auto grid = TerrainV2::Create(unsigned(side), unsigned(side), spacing, 4);
    grid.bottom = -100000;
    grid.top = 100000;
    // Iterate only the window, even when each owner spans many source pages.
    auto visit = [&](const Patch &patch, auto &&fn) {
        auto lo = glm::max(-patch.start, glm::ivec2(0));
        auto hi = glm::min(glm::ivec2(side - 1) - patch.start, cells);
        for (int z = lo.y; z <= hi.y; ++z)
            for (int x = lo.x; x <= hi.x; ++x) {
                const auto i = unsigned(z) * base.samplesX + unsigned(x);
                const auto j = (z + patch.start.y) * side + x + patch.start.x;
                if (!fn(i, j)) return false;
            }
        return true;
    };
    for (auto *tile : candidates) {
        const auto *d = tile->Definition();
        if (!d || !world.IsPublished(tile->owner)) continue;
        const auto delta = d->transform.position - origin;
        // Other base elevations, roads and projected charts are separate owners.
        // Never inspect a worker's pending source, which may be changing storage.
        if (delta.y != 0 || (!tile->source && !tile->pending) ||
            (tile->source && tile->source->chart)) continue;
        const glm::vec2 offset(delta.x, delta.z);
        const auto *s = tile->source.get();
        const auto size = s ? glm::vec2(s->samplesX - 1, s->samplesZ - 1) * s->spacing : span;
        if (!intersects(offset, size)) continue;
        if (tile->pending) {
            busy = true;
            return refuse("Connected terrain edit pending");
        }
        const auto &pose = d->transform;
        if (!s || !d->body || !d->body->enabled || d->body->sensor ||
            pose.scale != glm::vec3(1) || pose.rotation.x != 0 ||
            pose.rotation.y != 0 || pose.rotation.z != 0 ||
            s->samplesX != base.samplesX || s->samplesZ != base.samplesZ ||
            s->spacing != spacing || !s->edits.empty() ||
            s->layerTextures != base.layerTextures || s->layerColours != base.layerColours ||
            s->layerSurfaces != base.layerSurfaces || s->materialDetail != base.materialDetail)
            return refuse("Connected terrain needs matching active planar grids and layers without excavation");
        const glm::ivec2 index(glm::round(offset / span));
        if (glm::vec2(index) * span != offset || !required.erase({index.x, index.y}))
            return refuse("Connected terrain overlaps or has misaligned origins");
        patches.push_back({tile, index * cells - first});
        if (!visit(patches.back(), [&](unsigned i, int j) {
                const auto value = s->storage ? s->storage->Read(i) :
                                   RasterSample{s->heights[i], s->weights[i]};
                if (present[j] && (grid.heights[j] != value.height || grid.weights[j] != value.weights))
                    return refuse("Connected terrain has different shared heights or paint");
                present[j] = true;
                grid.heights[j] = value.height;
                grid.weights[j] = value.weights;
                return true;
            })) return false;
    }
    if (!required.empty()) return refuse("Connected brush reaches missing or unloaded terrain");
    // Corners of the scratch rectangle outside the disc need no owner. Ensure
    // no padding value can enter either a write or its smoothing kernel.
    const int halo = brush.kind == SurfaceBrush::Kind::Smooth ? 1 : 0;
    for (int z = 0; z < side; ++z)
        for (int x = 0; x < side; ++x) {
            const auto p = glm::vec2(x, z) * spacing - float(half) * spacing;
            if (glm::length(p - relative) >= brush.radius) continue;
            for (int dz = -halo; dz <= halo; ++dz)
                for (int dx = -halo; dx <= halo; ++dx)
                    if (x + dx < 0 || z + dz < 0 || x + dx >= side || z + dz >= side ||
                        !present[(z + dz) * side + x + dx])
                        return refuse("Connected brush requires complete live sample coverage");
        }
    std::vector<ChunkKey> ignored;
    if (!ApplySurfaceBrush(grid, {relative.x, local.y, relative.y}, brush, ignored, error))
        return false;
    std::vector<SurfaceEdit> edits;
    size_t changedSamples = 0, replacementChunks = 0;
    for (const auto &patch : patches) {
        auto *tile = patch.tile;
        const auto &s = *tile->source;
        RasterChanges changes;
        if (!visit(patch, [&](unsigned i, int j) {
                const auto value = s.storage ? s.storage->Read(i) :
                                   RasterSample{s.heights[i], s.weights[i]};
                if (value.height == grid.heights[j] && value.weights == grid.weights[j]) return true;
                if (++changedSamples > MaximumRasterChanges)
                    return refuse("Connected brush exceeds 65536 changed samples across owners");
                if (grid.heights[j] <= s.bottom || grid.heights[j] >= s.top)
                    return refuse("Connected brush exceeds a terrain owner's vertical bounds");
                changes[i] = {grid.heights[j], grid.weights[j]};
                return true;
            })) return false;
        edits.push_back({tile, {}, {}});
        if (changes.empty()) continue;
        auto &edit = edits.back();
        edit.next = std::make_shared<Source>(s);
        SetSamples(*edit.next, changes);
        if (!tile->baseAsset.empty() && edit.next->storage &&
            edit.next->storage->Changes().size() > MaximumRasterChanges)
            return refuse("Connected brush exceeds 65536 persistent samples on a landscape");
        if (brush.kind != SurfaceBrush::Kind::Paint) {
            const auto localPoint = point - tile->Definition()->transform.position;
            edit.dirty = Affected(s, {Edit::Kind::Remove, localPoint, brush.radius});
            replacementChunks += edit.dirty.size();
            if (edit.dirty.empty() || replacementChunks > 1024)
                return refuse("Connected brush needs 1 to 1024 replacement chunks");
        }
    }
    return SubmitGroup(edits, error);
} catch (const std::exception &e) {
    error = e.what();
    return false;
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
    const bool junction=bend.rows.empty();
    Source merged;
    if(peer && !TerrainPair::PairGrid(a,b,offset,merged,error,junction))return false;
    auto& grid=peer?merged:a;
    const auto halfOffset=offset*.5f;
    const auto translation=origin-base-halfOffset;
    if(junction){
        // Runtime junctions already contain the full contact footprint.
        if(!RoadSpline::GradePlanarDeck(grid,bend.surface,translation,shoulder,clearance,error))return false;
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
        for(auto& row:local.rows)row.center-=halfOffset;
        if(!RoadSpline::Grade(grid,local,profile,shoulder,clearance,stats,error))return false;
        const bool shaped=std::any_of(local.rows.begin(),local.rows.end(),[&](const auto& row){
            return row.right.y!=0 || row.center.y!=local.rows.front().center.y;
        });
        if(shaped && !RoadSpline::ClearDeck(grid,bend,translation,clearance,error))return false;
    }
    if(peer && !TerrainPair::Split(a,b,offset,merged,error))return false;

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
