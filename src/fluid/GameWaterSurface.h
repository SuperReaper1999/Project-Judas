#pragma once
#include "GameWater.h"
#include "MeshData.h"
namespace JudasWater {
// Render-only intervals. They continue water across moving-solid exclusions;
// they never change the solver's quantities, collision or buoyancy witnesses.
struct SurfaceField {
    glm::ivec3 cells{0};
    float spacing = 1;
    glm::vec3 origin{0};
    glm::quat rotation{1,0,0,0};
    // Lower/upper boundary, sheet, speed. A positive sheet is wet. Raw=1,
    // folded=.5 (height selection), identified>=2 (exact lookup). On mesh
    // vertices the latter travels negated in tangent.y in place of the
    // non-negative lower bound. The reference -1 keeps ordinary point queries.
    // Dry entries use the fourth lane as a next-wet-run index for bounded lookup.
    std::vector<glm::vec4> intervals;
    std::vector<glm::vec2> flow;
    // Per-run render history. Paired (height, wash speed, XZ drift) samples
    // are shared across views and uploaded only when the field changes.
    std::vector<glm::vec4> motion;
    // Two (previous, current) crest intensities per texel for single-sheet grids.
    std::vector<glm::vec4> crests;
    float blend=1;
    void PrepareMotion(const SurfaceField* before,float dt);
    // Only populated when a linked surface has different authored tints.
    // One colour/opacity per XZ column. Padding outside a branch is never water.
    std::vector<glm::vec4> columnStyles;
    bool sparse = false;
    bool ContainsColumn(int x,int z) const {
        const int i=Index(x,0,z);
        return i>=0 && (!sparse || intervals[i].z>=0);
    }
    struct Sample {float height=0,bottom=0,coverage=0;glm::vec2 gradient{0},velocity{0};};
    int Index(int x,int y,int z) const;
    Sample At(float x,float z,float referenceHeight,float referenceBottom=-1) const;
    void IdentifySheets();
    bool SameTopology(const SurfaceField&) const;
};
SurfaceField BuildSurfaceField(const Grid &, bool identifySheets=true);
MeshData BuildPoolSurface(const SurfaceField &, unsigned subdivisions=4, JobSystem *jobs=nullptr);
// Presentation only. An empty index stream denotes the ordinary expanded path.
MeshData BuildPoolRenderSurface(const SurfaceField &, unsigned subdivisions, JobSystem *jobs);
MeshData BuildPoolSurface(const Grid &);
} // namespace JudasWater
