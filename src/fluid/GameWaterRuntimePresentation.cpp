#include "ResourceManager.h"
#include "GameWaterRuntimeInternal.h"
#include "Renderer.h"
#include "SimulationTiming.h"
#include "RuntimeWorld.h"
#include "PerformanceProfiler.h"
#include <algorithm>
#include <limits>

namespace JudasWater {
namespace {
struct Tile {
    const Grid* grid;
    glm::ivec3 offset;
    glm::vec4 style;
    std::pair<std::uint64_t,std::uint64_t> input; // owner, physical revision
};

bool InView(const Grid& grid, Renderer& renderer) {
    const auto& c=grid.Configuration();
    VisualBounds bounds;
    for(int z:{0,1})for(int y:{0,1})for(int x:{0,1}){
        const auto p=grid.ToWorld(glm::vec3(c.cells)*c.cellSize*glm::vec3(x,y,z));
        bounds.Include(p+c.rotation*glm::vec3(0,.02f,0));
        bounds.Include(p-c.rotation*glm::vec3(0,.02f,0));
    }
    return renderer.IsVisible(bounds);
}

// Integer offsets come exclusively from validated reciprocal faces. A U folded
// back on itself may also touch at a face the author deliberately left closed.
// Don't accidentally open that boundary by packing the rectangles together.
bool Layout(const std::vector<Tile>& tiles, const std::vector<Grid::Link>& links,
            glm::ivec3& low, glm::ivec3& size) {
    glm::ivec3 high(0);
    low = glm::ivec3(0);
    for (const auto& tile : tiles) {
        low = glm::min(low,tile.offset);
        const auto end = tile.offset+tile.grid->Configuration().cells;
        high = glm::max(high,end);
        for (const auto& other : tiles) {
            if (tile.grid==other.grid) continue;
            const auto overlap = glm::min(end,other.offset+other.grid->Configuration().cells)
                                 -glm::max(tile.offset,other.offset);
            if (overlap.x>0 && overlap.z>0) return false;
            for (int axis : {0,2}) {
                if (end[axis]!=other.offset[axis] || overlap[2-axis]<=0) continue;
                if (std::none_of(links.begin(),links.end(),[&](const Grid::Link& link) {
                    return link.low==tile.grid && link.high==other.grid && link.axis==axis;
                })) return false;
            }
        }
    }
    size = high-low;
    // Bound padding too, e.g. a pair of long thin arms at right angles.
    return std::uint64_t(size.x)*size.y*size.z <= 262144;
}

SurfaceField JoinedField(const std::vector<Tile>& tiles, glm::ivec3 low, glm::ivec3 size) {
    const auto& first = *tiles.front().grid;
    SurfaceField field;
    field.cells = size;
    field.spacing = first.Configuration().cellSize;
    field.rotation = first.Configuration().rotation;
    field.origin = first.ToWorld(glm::vec3(low)*field.spacing);
    const auto count = std::size_t(size.x)*size.y*size.z;
    // Negative validity marks outside the footprint (distinct from a dry cell).
    field.intervals.resize(count,glm::vec4(-1,-1,-1,float(size.y)));
    field.flow.resize(count);
    if (std::any_of(tiles.begin(),tiles.end(),[&](const Tile& t){return t.style!=tiles.front().style;}))
        field.columnStyles.resize(std::size_t(size.x)*size.z,glm::vec4(0));
    std::size_t used = 0;
    for (const auto& tile : tiles) {
        const auto one = BuildSurfaceField(*tile.grid,false);
        const auto at = tile.offset-low;
        for (int z=0; z<one.cells.z; ++z) {
            for (int y=0; y<one.cells.y; ++y) {
                const int src = one.Index(0,y,z), dst = field.Index(at.x,y,at.z+z);
                std::copy_n(one.intervals.begin()+src,one.cells.x,field.intervals.begin()+dst);
                std::copy_n(one.flow.begin()+src,one.cells.x,field.flow.begin()+dst);
            }
            if (!field.columnStyles.empty())
                std::fill_n(field.columnStyles.begin()+(at.z+z)*size.x+at.x,one.cells.x,tile.style);
        }
        used += one.intervals.size();
    }
    field.sparse = used != count;
    field.IdentifySheets();
    return field;
}
} // namespace

void WorldSystem::ReleaseGraphics(Renderer& renderer) {
    for (auto& entry : regions_) {
        auto& region = *entry.second;
        for (auto& mesh : region.meshes) {
            renderer.DestroyMesh(mesh);
            mesh = {};
        }
        region.meshRevisions = {};
    }
}

void WorldSystem::Draw(Renderer& renderer,float alpha) const {
    if (regions_.empty()) return;
    const auto eye = glm::vec3(glm::inverse(renderer.ViewMatrix())[3]);
    auto submit = [&](const std::vector<Tile>& tiles, glm::ivec3 low={}, glm::ivec3 size={}) {
        // Cull as a connected surface. Frustum changes must not move the wave
        // origin or turn an off-camera neighbour into a visible wall.
        if (std::none_of(tiles.begin(),tiles.end(),[&](const auto& t){return InView(*t.grid,renderer);})) return;
        auto& root = *regions_.at(tiles.front().input.first);
        renderer.SetRenderLayer(world_.RenderLayerOf(root.owner));
        bool changed = root.surfaceInputs.size()!=tiles.size();
        float distance = std::numeric_limits<float>::max();
        for (std::size_t i=0;i<tiles.size();++i) {
            const auto& grid = *tiles[i].grid;
            const auto& c = grid.Configuration();
            distance = std::min(distance,glm::length(eye-grid.ToWorld(glm::vec3(c.cells)*c.cellSize*.5f)));
            if (!changed && root.surfaceInputs[i]!=tiles[i].input) changed = true;
        }
        const int authoredLod = distance<35 ? 0 : distance<100 ? 1 : 2;
        const unsigned lod = unsigned(std::clamp(authoredLod+renderer.Quality().waterSurfaceLodBias,0,2));
        const unsigned subdivision = lod==0 ? 4 : lod==1 ? 2 : 1;
        const auto now=world_.SimulationTimeSeconds();
        if (changed) {
            JUDAS_PROFILE_SCOPE("Grid water visual field");
            const bool sameGroup=root.surfaceInputs.size()==tiles.size() &&
                std::equal(tiles.begin(),tiles.end(),root.surfaceInputs.begin(),
                    [](const Tile& t,const auto& input){return t.input.first==input.first;});
            auto previous=std::move(root.surface);
            root.surface = tiles.size()==1 ? BuildSurfaceField(root.grid) : JoinedField(tiles,low,size);
            root.surfaceInputs.clear();
            for (const auto& tile : tiles) root.surfaceInputs.push_back(tile.input);
            ++root.surfaceRevision;
            if (!root.surface.SameTopology(root.surfaceReference)) {
                root.surfaceReference = root.surface;
                ++root.surfaceTopology;
            }
            const float elapsed=float(now-root.surfaceTime);
            root.surfaceStep=sameGroup && elapsed>0 && elapsed<=.067f ? elapsed : 0;
            root.surface.PrepareMotion(root.surfaceStep>0 ? &previous : nullptr,elapsed);
            root.surfaceTime=now;
        }
        // Use the same presentation clock as moving bodies. Multiple views
        // can read a tick without advancing it. No extrapolation while paused.
        const float lag=root.surfaceTime==now
            ? std::min(SimulationTiming::kFixedTimestep,root.surfaceStep)*(1-std::clamp(alpha,0.f,1.f)) : 0;
        root.surface.blend=lag>0 ? 1-lag/root.surfaceStep : 1;
        auto& handle = root.meshes[lod];
        if (!handle.IsValid() || root.meshRevisions[lod]!=root.surfaceTopology) {
            JUDAS_PROFILE_SCOPE("Grid water fine surface");
            auto *jobs = world_.Resources() ? world_.Resources()->Jobs() : nullptr;
            auto mesh = BuildPoolRenderSurface(root.surface, subdivision, jobs);
            if (!renderer.UpdateGridWaterMesh(handle,mesh)) return;
            root.meshRevisions[lod] = root.surfaceTopology;
            JUDAS_PROFILE_COUNTER("Grid water visible surface vertices",double(mesh.vertices.size()),ProfileCounterMode::Sum);
            JUDAS_PROFILE_COUNTER("Grid water surface indices",double(mesh.indices.size()),ProfileCounterMode::Sum);
            JUDAS_PROFILE_COUNTER("Grid water surface upload bytes",
                double(mesh.vertices.size()*sizeof(MeshVertex)+mesh.indices.size()*sizeof(std::uint32_t)),
                ProfileCounterMode::Sum);
        }
        BasicWaterSettings style;
        style.color = root.authored.color;
        style.opacity = root.authored.opacity;
        renderer.DrawGridWater(handle,root.surface,style,now-lag,root.surfaceRevision);
    };

    std::vector<const Region*> remaining;
    for (const auto& [id, region] : regions_) {
        if (world_.IsPublished(id) && world_.RenderVisible(id) && renderer.AllowsLayer(world_.RenderLayerOf(id)) &&
            (!region->planet || InView(region->grid, renderer)))
            remaining.push_back(region.get());
    }
    // Up to eight linked tanks plus standalone lakes. Start at the lowest visible owner so membership
    // and cache revisions are stable independent of the camera's position.
    std::vector<Tile> tiles;
    while (!remaining.empty()) {
        tiles.clear();
        auto take = [&](auto it,glm::ivec3 offset) {
            const auto* r = *it;
            tiles.push_back({&r->grid,offset,{r->authored.color,r->authored.opacity},{r->owner,r->revision}});
            remaining.erase(it);
        };
        take(remaining.begin(),glm::ivec3(0));
        for (std::size_t i=0;i<tiles.size();++i) {
            for (const auto& link : links_) {
                const bool positive = link.low==tiles[i].grid;
                if (!positive && link.high!=tiles[i].grid) continue;
                const auto* peer = positive ? link.high : link.low;
                auto it=std::find_if(remaining.begin(),remaining.end(),[&](auto r){return &r->grid==peer;});
                if (it==remaining.end()) continue;
                auto offset = tiles[i].offset;
                offset[link.axis]+=(positive ? 1 : -1)*link.low->Configuration().cells[link.axis];
                take(it,offset);
            }
        }
        glm::ivec3 low(0),size(0);
        if (tiles.size()==1 || Layout(tiles,links_,low,size)) submit(tiles,low,size);
        else for (const auto& tile : tiles) submit({tile});
    }
    renderer.SetRenderLayer(0);
}
} // namespace JudasWater
