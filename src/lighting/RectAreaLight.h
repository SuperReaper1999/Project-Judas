#pragma once

#include <cmath>
#include <glm/glm.hpp>

// Local world chart, full extents in world units. The emitting side faces
// direction. widthAxis sets roll, with its component along direction removed.
// Radiance is linear per unit projected area, independent of the extents.
struct RectAreaLight {
    glm::vec3 centre{0};
    glm::vec3 direction{0, 0, -1};
    glm::vec3 widthAxis{1, 0, 0};
    glm::vec2 size{1};
    glm::vec3 radiance{1};
};

namespace JudasRender {
struct RectFrame {
    glm::vec3 normal, right;
};

// Keep arithmetic within the local float chart. Reject ill-conditioned frames
// before normalizing and leave the output untouched on failure.
inline bool PrepareRectAreaLight(const RectAreaLight& light, RectFrame& frame) {
    const auto bounded = [](glm::vec3 v) {
        return glm::all(glm::lessThanEqual(glm::abs(v), glm::vec3(1.e6f)));
    };
    if (!bounded(light.centre) || !bounded(light.direction) || !bounded(light.widthAxis) ||
        !bounded(light.radiance) || glm::any(glm::lessThan(light.radiance, glm::vec3(0))) ||
        !glm::all(glm::greaterThanEqual(light.size, glm::vec2(.001f))) ||
        !glm::all(glm::lessThanEqual(light.size, glm::vec2(1.e5f))))
        return false;
    if (glm::length(light.direction) < 1.e-5f || glm::length(light.widthAxis) < 1.e-5f)
        return false;
    const auto normal = glm::normalize(light.direction);
    const auto up = glm::cross(normal, glm::normalize(light.widthAxis));
    if (glm::length(up) < .001f) return false;
    frame = {normal, glm::cross(glm::normalize(up), normal)};
    return true;
}
} // namespace JudasRender
