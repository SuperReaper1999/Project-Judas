#pragma once
#include "../RuntimeWorld.h"
#include "../PerformanceProfiler.h"

namespace ScriptQueries {
struct PreparedCast {
    std::string kind;
    BodyTransform pose;
    glm::vec3 direction{0}, halfExtents{0};
    float maximum = 0, radius = 0, halfHeight = 0;
};

inline bool Validate(const PreparedCast &request, std::string &error) {
    const auto &kind = request.kind;
    if (kind != "ray" && kind != "sphere" && kind != "cylinder" && kind != "capsule" && kind != "box") {
        error = "unknown cast shape";
        return false;
    }
    // These are the existing PhysicsWorld::Cast admissibility rules, evaluated
    // before the batch's first query (double norms preserve tiny directions).
    auto q = request.pose.rotation;
    double q2 = glm::dot(glm::dvec4(q.x, q.y, q.z, q.w), glm::dvec4(q.x, q.y, q.z, q.w));
    double d2 = glm::dot(glm::dvec3(request.direction), glm::dvec3(request.direction));
    if (request.maximum < 0 || d2 <= 0 || !std::isfinite(q2) || q2 <= 0) {
        error = "cast requires nonzero orientation/direction and nonnegative distance";
        return false;
    }
    if ((kind == "cylinder" && (request.radius <= 0 || request.halfHeight <= 0)) || request.radius < 0 || request.halfHeight < 0 ||
        (kind == "box" && (request.halfExtents.x <= 0 || request.halfExtents.y <= 0 ||
                           request.halfExtents.z <= 0))) {
        error = "invalid cast dimensions";
        return false;
    }
    return true;
}

inline PhysicsCastHit Execute(RuntimeWorld &world, const PreparedCast &request, const PhysicsQueryFilter &filter) {
    JUDAS_PROFILE_SCOPE("Physics query geometry");
    JUDAS_PROFILE_COUNTER("Physics geometric queries", 1, ProfileCounterMode::Sum);
    if (request.kind == "ray")
        return world.Physics().Raycast(request.pose.position, request.direction,
                                       request.maximum, filter);
    if (request.kind == "sphere")
        return world.Physics().SphereCast(request.pose.position, request.radius,
                                          request.direction, request.maximum, filter);
    if (request.kind == "cylinder")
        return world.Physics().CylinderCast(request.pose, request.radius, request.halfHeight,
                                           request.direction, request.maximum, filter);
    if (request.kind == "capsule")
        return world.Physics().CapsuleCast(request.pose, request.radius, request.halfHeight,
                                           request.direction, request.maximum, filter);
    return world.Physics().BoxCast(request.pose, request.halfExtents, request.direction,
                                   request.maximum, filter);
}

}
