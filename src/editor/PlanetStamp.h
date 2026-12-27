#pragma once
#include "EditorDocument.h"
#include "TerrainRevision.h"
#include "terrain/TerrainAsset.h"
#include "terrain/TerrainPlanetBinding.h"
#include <map>

// A height patch belongs to the geographic provider, not to any of its
// transient render leaves. Attached native assets pin the complete provider
// fingerprint, so even untouched ones must be rebound in the same transaction.
namespace PlanetStamp {
inline bool Apply(EditorContext &ctx, SceneObjectId id, glm::dvec3 direction, double width,
                  double elevation, std::string &error) {
    auto &doc = ctx.document;
    const auto &scene = doc.GetScene();
    const auto *owner = scene.Find(id);
    if (!owner || !owner->planet || doc.EditInProgress() || ctx.phase != EditorPanelPhase::Edit ||
        owner->prefabRoot || owner->parent || !ctx.project.IsLoaded()) {
        error = "Select a scene planet in Edit and finish the current edit first.";
        return false;
    }
    auto settings = *owner->planet;
    if (!(width >= 2 * settings.collisionSpacing && width < settings.radius &&
          std::isfinite(elevation) && elevation != 0 && glm::length(direction) > 0)) {
        error = "Use a nonzero rise or drop and a half width of at least two collision spacings, below the radius.";
        return false;
    }
    PlanetHeightPatch patch;
    patch.direction = glm::normalize(direction);
    patch.extent = width;
    patch.heights.assign(4, elevation);
    settings.patches.push_back(patch);
    if (!ValidatePlanetSettings(settings, error)) return false;
    try {
        const PlanetSurface before(*owner->planet), after(settings);
        std::map<SceneObjectId, TerrainV2::Source> updated;
        size_t cells = 0, chunks = 0;
        for (const auto &o : scene.Objects()) {
            if (!o.landscape || o.landscape->planet != id) continue;
            const auto *asset = ctx.assets.Find(o.landscape->asset);
            TerrainV2::AssetPages pages;
            if (!o.body || !o.render || !asset || asset->missing || !pages.Open(asset->path, error)) {
                error = "Restore the missing planet terrain or collider on " + o.name + " first.";
                return false;
            }
            const auto &m = pages.Index().metadata;
            if (!m.chart || !TerrainV2::ValidatePlanetBinding(o, m, owner, scene.Settings().worldOrigin, error))
                return false;
            cells += size_t(m.samplesX - 1) * (m.samplesZ - 1);
            chunks += m.ChunksX() * m.ChunksZ();
            if (cells > 524288 || chunks > 1024 || !m.edits.empty()) {
                error = "Planet stamps support up to 524288 attached cells and 1024 chunks without volume edits.";
                return false;
            }
            auto &s = updated[o.id];
            if (!pages.ReadAll(s, error) || !TerrainV2::Validate(s, error)) return false;
            const auto key = s.chart->tile;
            TerrainV2::Source oldGrid, newGrid;
            TerrainV2::PlanetChart oldChart, newChart;
            const unsigned n = s.samplesX - 1;
            if (!TerrainV2::CreatePlanetChart(before, key, n, oldGrid, oldChart, error) ||
                !TerrainV2::CreatePlanetChart(after, key, n, newGrid, newChart, error)) return false;
            // Keep local sculpt residuals, paint and the original chart frame.
            // Provider samples at a shared rim have zero residual by contract.
            for (size_t i = 0; i < s.heights.size(); ++i)
                s.heights[i] = newGrid.heights[i] + (s.heights[i] - oldGrid.heights[i]);
            s.chart->rim = newChart.rim;
            s.chart->surfaceFingerprint = newChart.surfaceFingerprint;
            if (!TerrainV2::Validate(s, error)) return false;
        }
        Scene candidate = scene;
        candidate.Find(id)->planet = settings;
        for (const auto &[tile, source] : updated) {
            TerrainRevision::Products products;
            if (!TerrainRevision::Cook(source, ctx, products, "planet-", error)) return false;
            TerrainRevision::Install(candidate.Find(tile), products);
        }
        if (!TerrainV2::ValidatePlanetTerrains(candidate, &ctx.assets, error)) return false;
        doc.BeginEdit();
        doc.GetScene() = std::move(candidate);
        doc.CommitEdit();
        error = doc.ValidationError();
        return error.empty();
    } catch (const std::exception &e) {
        if (doc.EditInProgress()) doc.CancelEdit();
        error = e.what();
        return false;
    }
}

// Intersect the selected reference sphere in double precision. Other planets
// and objects never acquire ownership just because they lie on the same ray.
inline bool Pick(const PlanetSettings &p, glm::dvec3 eye, glm::dvec3 ray, glm::dvec3 &direction) {
    const auto offset = eye - p.center;
    ray = glm::normalize(ray);
    const double along = -glm::dot(offset, ray);
    const auto closest = offset + along * ray;
    const auto h2 = p.radius * p.radius - glm::dot(closest, closest);
    if (!(along > 0 && h2 > 0)) return false;
    direction = glm::inverse(glm::normalize(p.rotation)) *
                glm::normalize(closest - ray * std::sqrt(h2));
    return true;
}
} // namespace PlanetStamp
