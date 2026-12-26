#pragma once
#include "LandscapeScope.h"
#include "terrain/TerrainMetadata.h"
#include "terrain/TerrainSource.h"
#include <algorithm>
#include <set>

// Discovery is separate from the chart adapter. An operation supplies a conservative
// world footprint; the brush uses the entire connected preview (the stroke is not
// known yet). Only owners of changed samples are published.
namespace LandscapeScope {
template<class Intersects>
bool DiscoverPlanar(const Scene &scene, const SceneObject &seed, Intersects intersects,
                    std::vector<SceneObjectId> &owners, std::string &error) {
    owners = {seed.id};
    for (size_t i = 0; i < owners.size(); ++i) {
        const auto &a = *scene.Find(owners[i]);
        for (const auto &b : scene.Objects()) {
            if (!Tile(&b) || a.id == b.id || !intersects(b)) continue;
            const auto delta = b.transform.position - a.transform.position;
            const auto size = a.render->halfExtents + b.render->halfExtents;
            const float x = std::abs(delta.x) - size.x, z = std::abs(delta.z) - size.z;
            if (x > 0 || z > 0 || (x == 0 && z == 0)) continue;
            if (!Edge(a, b)) {
                error = "Overlapping or misaligned terrain at " + b.name + ". Check placement before brushing.";
                return false;
            }
            if (std::find(owners.begin(), owners.end(), b.id) == owners.end()) {
                if (owners.size() >= 1024) {
                    error = "Connected preview exceeds the 1024 active chunk budget.";
                    return false;
                }
                owners.push_back(b.id);
            }
        }
    }
    return true;
}

struct Patch {
    TerrainV2::Source original;
    unsigned x = 0, z = 0;
    template<class F> void Samples(const TerrainV2::Source &grid, F visit) const {
        for (unsigned j = 0; j < original.samplesZ; ++j)
            for (unsigned i = 0; i < original.samplesX; ++i)
                visit(j * original.samplesX + i, (z + j) * grid.samplesX + x + i);
    }
    bool Changed(const TerrainV2::Source &grid) const {
        bool changed = false;
        Samples(grid, [&](unsigned i, unsigned k) {
            changed |= original.heights[i] != grid.heights[k] || original.weights[i] != grid.weights[k];
        });
        return changed;
    }
    TerrainV2::Source Extract(const TerrainV2::Source &grid) const {
        auto result = original;
        Samples(grid, [&](unsigned i, unsigned k) {
            result.heights[i] = grid.heights[k];
            result.weights[i] = grid.weights[k];
        });
        return result;
    }
};

// Preview needs a dense rectangle. Never fill an absent tile with fabricated ground.
template<class Tiles>
bool Assemble(Tiles &tiles, glm::vec3 &centre, TerrainV2::Source &grid, std::string &error, bool heightsOnly = false) {
    const auto &a = tiles.front().patch.original;
    auto lo = tiles.front().position, hi = lo;
    for (const auto &t : tiles) {
        lo = glm::min(lo, t.position);
        hi = glm::max(hi, t.position);
    }
    centre = lo + (hi - lo) * .5f;
    grid = a;
    grid.edits.clear();
    std::set<std::pair<unsigned, unsigned>> used;
    for (auto &t : tiles) {
        auto &p = t.patch;
        const auto &s = p.original;
        if (s.chart || s.storage || (!heightsOnly && !s.edits.empty()) || s.samplesX != a.samplesX || s.samplesZ != a.samplesZ ||
            s.spacing != a.spacing || (!heightsOnly && (s.layerTextures != a.layerTextures || s.layerColours != a.layerColours ||
            s.layerSurfaces != a.layerSurfaces || s.materialDetail != a.materialDetail)) ||
            s.weights.size() != s.heights.size() || s.heights.size() != size_t(a.samplesX)*a.samplesZ) {
            error = heightsOnly ? "Roads need matching planar grids." :
                                  "Connected brush needs matching planar grids and paint layers without volume edits.";
            return false;
        }
        for (auto edit : s.edits) {
            edit.point += t.position - centre;
            grid.edits.push_back(edit);
        }
        const auto delta = t.position - lo;
        if (delta.y != 0 || !(delta.x <= 4096*a.spacing && delta.z <= 4096*a.spacing)) {
            error = "Use level terrain bases within the 4097 sample preview span.";
            return false;
        }
        p.x = unsigned(std::round(delta.x / a.spacing));
        p.z = unsigned(std::round(delta.z / a.spacing));
        if (p.x*a.spacing != delta.x || p.z*a.spacing != delta.z ||
            p.x % (a.samplesX-1) || p.z % (a.samplesZ-1) || !used.emplace(p.x, p.z).second) {
            error = "Terrain origins must align exactly without overlaps.";
            return false;
        }
        grid.samplesX = std::max(grid.samplesX, p.x + a.samplesX);
        grid.samplesZ = std::max(grid.samplesZ, p.z + a.samplesZ);
        grid.bottom = std::max(grid.bottom, s.bottom);
        grid.top = std::min(grid.top, s.top);
    }
    if ((grid.samplesX-1)/(a.samplesX-1) * ((grid.samplesZ-1)/(a.samplesZ-1)) != tiles.size()) {
        error = "Use a rectangular terrain block. Add missing neighbours or select a single seam.";
        return false;
    }
    if (!TerrainV2::ValidateMetadata(grid,error) || !TerrainV2::ValidateActiveChunkBudget(grid,error)) return false;
    const size_t count = size_t(grid.samplesX)*grid.samplesZ;
    grid.heights.resize(count);
    grid.weights.resize(count);
    std::vector<bool> seen(count);
    for (const auto &t : tiles) {
        const auto &s = t.patch.original;
        bool mismatch = false;
        t.patch.Samples(grid, [&](unsigned i, unsigned k) {
            mismatch |= seen[k] && (grid.heights[k] != s.heights[i] || (!heightsOnly && grid.weights[k] != s.weights[i]));
            grid.heights[k] = s.heights[i];
            grid.weights[k] = s.weights[i];
            seen[k] = true;
        });
        if (mismatch) {
            error = "Shared heights or paint differ. Align the terrain edges first.";
            return false;
        }
    }
    return TerrainV2::Validate(grid,error);
}
} // namespace LandscapeScope
