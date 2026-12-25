#pragma once

#include "EditorPanels.h"
#include "terrain/TerrainAsset.h"
#include "terrain/TerrainComponent.h"
#include <algorithm>

// Neighbouring tiles remain ordinary, independently editable terrain assets.
// Capture only validated placement and page receipts on the main thread.
namespace TerrainNeighbour {
struct Edge {
    std::string path, fingerprint;
    int x, z; // existing tile relative to the new one
    bool operator==(const Edge &o) const {
        return path == o.path && fingerprint == o.fingerprint && x == o.x && z == o.z;
    }
};
struct Plan {
    SceneObjectId anchor = 0;
    glm::ivec2 direction{};
    glm::vec3 position{};
    std::vector<Edge> touching;
};

inline bool PlanAt(const Scene &scene, const AssetDatabase &assets, SceneObjectId id, glm::ivec2 direction,
                   Plan &result, std::string &error) {
    auto fail = [&](const std::string &why) { error = why; return false; };
    const auto *anchor = scene.Find(id);
    if (!anchor || !anchor->landscape || anchor->landscape->planet ||
        std::abs(direction.x) + std::abs(direction.y) != 1)
        return fail("Choose one edge of a planar landscape.");
    auto read = [&](const SceneObject &o, TerrainV2::AssetPages &pages) {
        if (o.prefabRoot || !o.render || !o.render->visible || !o.body || !o.body->enabled ||
            o.transform.rotation != glm::quat(1, 0, 0, 0) || !TerrainV2::ValidateOwnerPlacement(o, error))
            return fail("Use visible, unrotated, unit-scale landscape roots with collision enabled.");
        const auto *asset = assets.Find(o.landscape->asset);
        if (!asset || asset->missing || asset->type != AssetType::Terrain)
            return fail("Rebuild the missing terrain asset first.");
        return pages.Open(asset->path, error);
    };
    TerrainV2::AssetPages base;
    if (!read(*anchor, base)) return false;
    const auto &s = base.Index().metadata;
    if (s.chart || s.samplesX > 513 || s.samplesZ > 513)
        return fail("Choose a planar landscape up to 513 by 513 samples.");
    const float width = (s.samplesX - 1) * s.spacing, depth = (s.samplesZ - 1) * s.spacing;
    const auto shift = glm::vec3(width * direction.x, 0, depth * direction.y);
    const auto at = anchor->transform.position + shift;
    if (at - anchor->transform.position != shift)
        return fail("Move the landscape closer to the scene origin to align these samples exactly.");

    Plan next{id, direction, at, {}};
    for (const auto &o : scene.Objects()) {
        if (!o.landscape || o.landscape->planet) continue;
        TerrainV2::AssetPages other;
        if (o.id != id && !read(o, other)) return false;
        const auto &index = (o.id == id ? base : other).Index();
        const auto &tile = index.metadata;
        const auto delta = o.transform.position - at;
        const float x = std::abs(delta.x), z = std::abs(delta.z);
        const float spanX = (width + (tile.samplesX - 1) * tile.spacing) * .5f;
        const float spanZ = (depth + (tile.samplesZ - 1) * tile.spacing) * .5f;
        if (x > spanX || z > spanZ) continue;
        if (x < spanX && z < spanZ)
            return fail("That space is occupied by " + o.name + ". Choose another edge.");
        if (tile.chart || tile.samplesX != s.samplesX || tile.samplesZ != s.samplesZ ||
            tile.spacing != s.spacing || delta.y != 0 || (x != 0 && x != width) || (z != 0 && z != depth))
            return fail("Touching landscapes must match the grid and base elevation.");
        if (tile.layerTextures != s.layerTextures || tile.layerColours != s.layerColours ||
            tile.layerSurfaces != s.layerSurfaces || tile.materialDetail != s.materialDetail)
            return fail("Match the paint layers on the touching landscapes first.");
        // A new heightfield cannot continue an excavation through its boundary.
        for (const auto &edit : tile.edits)
            if (std::abs(edit.point.x + delta.x) <= width * .5f + edit.radius + tile.spacing &&
                std::abs(edit.point.z + delta.z) <= depth * .5f + edit.radius + tile.spacing)
                return fail("There is a cave or rock edit on that edge. Choose a clear side.");
        const int dx = (delta.x > 0) - (delta.x < 0), dz = (delta.z > 0) - (delta.z < 0);
        for (const auto &edge : next.touching)
            if (edge.x == dx && edge.z == dz) return fail("Overlapping landscapes meet here.");
        next.touching.push_back({assets.Find(o.landscape->asset)->path, index.fingerprint, dx, dz});
    }
    result = std::move(next);
    return true;
}

// Pin each existing edge (including painted weights). Ease the first few
// rows into a level, sculptable interior. Never modify the parent or mirror
// whole hills, excavations, road recipes or water into the new asset.
inline bool Generate(const Plan &plan, TerrainV2::Source &out, std::string &error) {
    struct Sample { float h; glm::vec4 paint; };
    struct Border { int dx, dz; std::vector<Sample> samples; };
    std::vector<Border> borders;
    double sum = 0;
    size_t count = 0;
    for (const auto &tile : plan.touching) {
        TerrainV2::AssetPages pages;
        if (!pages.Open(tile.path, error)) return false;
        if (pages.Index().fingerprint != tile.fingerprint) {
            error = "Landscape changed. Choose the edge again.";
            return false;
        }
        TerrainV2::Source source;
        if (!pages.ReadAll(source, error)) return false;
        if (borders.empty() || (tile.x == -plan.direction.x && tile.z == -plan.direction.y))
            out = pages.Index().metadata;
        Border edge{tile.x, tile.z, {}};
        const auto nx = source.samplesX, nz = source.samplesZ;
        for (unsigned z = 0; z < (tile.z ? 1 : nz); ++z)
            for (unsigned x = 0; x < (tile.x ? 1 : nx); ++x) {
                const auto i = (tile.z < 0 ? nz - 1 : z) * nx + (tile.x < 0 ? nx - 1 : x);
                edge.samples.push_back({source.heights[i], source.weights[i]});
                sum += source.heights[i];
                ++count;
            }
        borders.push_back(std::move(edge));
    }
    if (!count) { error = "Select a landscape to extend."; return false; }
    out.edits.clear();
    const unsigned nx = out.samplesX, nz = out.samplesZ;
    out.heights.resize(nx * nz);
    out.weights.resize(nx * nz);
    const float level = float(sum / count);
    for (unsigned z = 0; z < nz; ++z)
        for (unsigned x = 0; x < nx; ++x) {
            const Sample *pin = nullptr;
            float total = 0, height = 0;
            glm::vec4 weights(0);
            for (const auto &edge : borders) {
                const unsigned dx = edge.dx < 0 ? x : edge.dx > 0 ? nx - 1 - x : 0;
                const unsigned dz = edge.dz < 0 ? z : edge.dz > 0 ? nz - 1 - z : 0;
                const auto &sample = edge.samples[(edge.dx ? 0 : x) + (edge.dz ? 0 : z)];
                const float distance = float(dx + dz);
                if (!distance) {
                    if (pin && (pin->h != sample.h || pin->paint != sample.paint)) {
                        error = "The existing tiles disagree at a shared corner. Choose a different edge.";
                        return false;
                    }
                    pin = &sample;
                } else {
                    const float weight = 1 / (distance * distance);
                    total += weight;
                    height += weight * glm::mix(sample.h, level, glm::smoothstep(0.f, 16.f, distance));
                    weights += weight * sample.paint;
                }
            }
            out.heights[z * nx + x] = pin ? pin->h : height / total;
            out.weights[z * nx + x] = pin ? pin->paint : weights / total;
        }
    return TerrainV2::Validate(out, error);
}
} // namespace TerrainNeighbour
