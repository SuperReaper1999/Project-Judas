#pragma once
#include "CollisionShapes.h"
#include <stdexcept>

// Compound children retain the scene's physical dimensions and stable key.
// Axial children use the same straight half-length as standalone scene bodies.
inline Shape CompoundPrimitive(const CompoundBox& child) {
    switch(child.type) {
        case ShapeType::Sphere: return Shape::Sphere(child.radius);
        case ShapeType::Box: return Shape::Box(child.halfExtents);
        case ShapeType::Capsule: return Shape::Capsule(child.radius,child.halfExtents.y);
        case ShapeType::Cylinder: return Shape::Cylinder(child.radius,child.halfExtents.y);
        case ShapeType::ConvexHull: return Shape::Cooked(child.asset,child.assetId);
        default: throw std::invalid_argument("unsupported compound child shape");
    }
}

inline bool ValidAxialChild(const CompoundBox& child) {
    return !AxialShape(child.type) || (child.radius>0 && std::isfinite(child.radius) &&
           child.halfExtents.y>0 && std::isfinite(child.halfExtents.y) &&
           child.assetId.empty() && !child.asset);
}
