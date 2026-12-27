#pragma once
#include "PlanetTiles.h"
#include <algorithm>
#include <cmath>
#include <set>

// Locate across each edge independently of the renderer's leaf index.
// Compare the fine sample against the actual triangle of its neighbour,
// including mixed levels, cube-face changes and intermediate morphs.
inline double MaximumPlanetSeam(const PlanetTiles &planet) {
    const auto n = planet.surface.settings.segments;
    const auto leaves = planet.Leaves();
    const std::set<PlanetTileKey> keys(leaves.begin(), leaves.end());
    auto find = [&](glm::dvec3 d) {
        auto k = PlanetSurface::Locate(d, 26);
        while (k.level && !keys.count(k)) k = k.Parent();
        return k;
    };
    auto sample = [&](PlanetTileKey k, glm::dvec3 d) {
        const auto uv = PlanetSurface::FaceCoordinates(k.face, d);
        const double count = 1u << k.level;
        const double sx = std::clamp(((uv.x + 1) * .5 * count - k.x) * n, 0., double(n));
        const double sy = std::clamp(((uv.y + 1) * .5 * count - k.y) * n, 0., double(n));
        const unsigned x = std::min(unsigned(sx), n - 1), y = std::min(unsigned(sy), n - 1);
        const double u = sx - x, v = sy - y;
        const auto a = planet.RenderPoint(k, x, y), c = planet.RenderPoint(k, x + 1, y + 1);
        return v <= u ? a * (1 - u) + planet.RenderPoint(k, x + 1, y) * (u - v) + c * v
                      : a * (1 - v) + c * u + planet.RenderPoint(k, x, y + 1) * (v - u);
    };
    double worst = 0;
    for (auto k : leaves) {
        const double count = 1u << k.level, epsilon = std::ldexp(1., -int(k.level)) * 1e-5;
        for (unsigned edge = 0; edge < 4; ++edge) {
            for (unsigned i = 0; i <= n; ++i) {
                const unsigned x = edge < 2 ? (edge ? n : 0) : i, y = edge < 2 ? i : (edge == 3 ? n : 0);
                const double u = 2 * (k.x + double(x) / n) / count - 1;
                const double v = 2 * (k.y + double(y) / n) / count - 1;
                const auto d = PlanetSurface::Direction(k.face, u, v);
                const auto other = find(PlanetSurface::Direction(k.face,
                    u + (edge == 0 ? -epsilon : edge == 1 ? epsilon : 0),
                    v + (edge == 2 ? -epsilon : edge == 3 ? epsilon : 0)));
                worst = std::max(worst, glm::length(planet.RenderPoint(k, x, y) - sample(other, d)));
            }
        }
    }
    return worst;
}
