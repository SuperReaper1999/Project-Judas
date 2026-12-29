#pragma once
#include "CollisionAsset.h"
#include "CollisionShapes.h"

namespace JudasPhysicsDetail {
inline constexpr unsigned kMeshBatchMinimum = 32;

// Body shapes hold immutable shared ownership until the joined batch returns.
// PrimitiveAt must never enter a streaming callback on a helper.
inline bool ResidentMeshBox(const Shape &a, const Shape &b) {
    const Shape &mesh = a.type == ShapeType::TriangleMesh ? a : b;
    const Shape &box = a.type == ShapeType::TriangleMesh ? b : a;
    return mesh.type == ShapeType::TriangleMesh && mesh.asset && !mesh.asset->acquirePage &&
           box.type == ShapeType::Box && !box.asset;
}
}
