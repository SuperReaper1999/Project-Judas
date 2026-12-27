#pragma once
#include "Scene.h"
#include "terrain/TerrainPlanetBinding.h"
#include <algorithm>
#include <map>

namespace PlanetWater {
// The fluid solver samples a volume before streamed planet colliders exist.
// Require projected Terrain V2 coverage of the whole rectangular grid, not
// just the wet polygon, its centre or the player's current collision bubble.
struct Bounds {
    glm::dvec3 centre, half;
    Bounds(glm::vec3 bottom, const SceneFluidVolumeComponent &grid)
        : centre(glm::dvec3(bottom) + glm::dvec3(grid.LocalCenter())), half(grid.HalfExtents()) {}

    bool Covered(const PlanetSettings &planet, glm::dvec3 origin,
                 const std::map<SceneObjectId, TerrainV2::Source> &tiles,
                 SceneObjectId &anchor, std::string &error) const {
        const auto offset = centre - (planet.center - origin);
        const auto near = glm::length(glm::max(glm::abs(offset) - half, glm::dvec3(0)));
        const auto far = glm::length(glm::abs(offset) + half);
        const auto inverse = glm::inverse(glm::normalize(planet.rotation));
        const unsigned level = PlanetCollisionLevel(planet);
        const int count = 1 << level;
        anchor = 0;
        auto refuse = [&] {
            error = "Cover the whole Advanced grid with attached Terrain V2 patches. "
                    "Shrink the water, add the missing patch or choose Basic.";
            return false;
        };
        if (!(near > 0) || !std::isfinite(far)) return refuse();
        // Native Terrain V2 cutouts require an interior cube-face tile.
        // A single face is a convex cone. If it contains all eight corners,
        // face coordinates have positive denominators and extrema at corners.
        const auto face = PlanetSurface::Locate(inverse * offset, 0).face;
        glm::dvec2 lo(1), hi(-1);
        for (int i = 0; i < 8; ++i) {
            const auto point = inverse * (offset + half * glm::dvec3(
                i & 1 ? 1 : -1, i & 2 ? 1 : -1, i & 4 ? 1 : -1));
            if (PlanetSurface::Locate(point, 0).face != face) {
                error = "This Advanced grid crosses a cube face. Use Basic water or move the site "
                        "inside one face with continuous terrain patches.";
                return false;
            }
            const auto uv = PlanetSurface::FaceCoordinates(face, point);
            lo = glm::min(lo, uv);
            hi = glm::max(hi, uv);
        }
        if (hi.x <= lo.x || hi.y <= lo.y) return refuse();
        const glm::ivec2 begin(glm::floor((lo + 1.) * (.5 * count)));
        const glm::ivec2 end(glm::ceil((hi + 1.) * (.5 * count)));
        // Validated attached charts never overlap. Count their intersections
        // at the common physical level without expanding a huge tile range.
        std::int64_t covered = 0;
        for (const auto &[id, source] : tiles) {
            const auto key = source.chart->tile;
            if (key.face != face || key.level > level) continue;
            const int scale = 1 << (level - key.level);
            const auto first = glm::ivec2(key.x, key.y) * scale;
            const auto span = glm::min(end, first + scale) - glm::max(begin, first);
            if (span.x <= 0 || span.y <= 0) continue;
            if (source.bottom > near - planet.radius || source.top < far - planet.radius)
                return refuse();
            covered += std::int64_t(span.x) * span.y;
            if (!anchor) anchor = id;
        }
        if (covered != std::int64_t(end.x - begin.x) * (end.y - begin.y)) return refuse();
        return anchor || refuse();
    }
};
} // namespace PlanetWater
