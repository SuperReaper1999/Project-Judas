#pragma once
#include "PlanetTerrain.h"
#include "planet/PlanetGeography.h"
#include <algorithm>

// World-independent model directions. Both provider pages and native terrain
// samples evaluate the same swept brush, including at cube corners.
inline double PlanetBrushWeight(const std::vector<glm::dvec3> &path, double radius,
                                double width, glm::dvec3 d) {
    double best = glm::length(d - path.front());
    for (size_t i = 1; i < path.size(); ++i) {
        const auto a = path[i-1], delta = path[i] - a;
        const double l2 = glm::dot(delta, delta);
        if (l2 < 1e-20) continue;
        const auto nearest = glm::normalize(a + delta * std::clamp(glm::dot(d-a, delta)/l2, 0., 1.));
        best = std::min(best, glm::length(d - nearest));
    }
    const double t = std::max(0., 1 - best * radius / width);
    return t*t*(3-2*t);
}

inline glm::vec4 BlendPlanetPaint(glm::vec4 weights, const PlanetPaintStroke &stroke,
                                  double radius, glm::dvec3 d) {
    glm::vec4 layer(0);
    layer[stroke.layer] = 1;
    return glm::mix(weights,layer,float(PlanetBrushWeight(stroke.path,radius,stroke.width,d)));
}

inline glm::vec4 PlanetPaintWeights(const PlanetSettings &settings, glm::dvec3 d) {
    glm::vec4 weights(1,0,0,0);
    for (const auto &stroke : settings.paint)
        weights = BlendPlanetPaint(weights,stroke,settings.radius,d);
    return settings.geography?settings.geography->Paint(d,weights):weights;
}
