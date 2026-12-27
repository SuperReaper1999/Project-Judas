#pragma once

#include "PlanetGeography.h"
#include "Scene.h"

// Geographic construction keeps its authored collider setting and immutable
// shape. Only the proxy inside the local collision chart can participate.
// Ordinary bodies, including independent physical children, retain the
// original admission rules. A collider disabled by the game stays disabled.
namespace PlanetResidency {
inline constexpr double ChartRadius=8192.;

inline bool Inside(glm::vec3 anchor) {
    return glm::length(glm::dvec3(anchor))<=ChartRadius;
}
inline bool StaticFeature(const PlanetGeography::Active &planets,const SceneObject &o) {
    if(planets.empty() || !o.body || o.body->motion!=SceneBodyMotion::Static)return false;
    auto *p=PlanetGeography::Find(planets,o.id);
    return p && (p->foundation || !p->mesh.empty());
}
inline bool CollisionEnabled(const PlanetGeography::Active &planets,const SceneObject &o,bool enabled) {
    return enabled && (planets.empty() || Inside(o.transform.position) || !StaticFeature(planets,o));
}
} // namespace PlanetResidency
