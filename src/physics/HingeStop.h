#pragma once

#include "JointTypes.h"
#include "RigidBody.h"
#include <algorithm>

namespace JudasPhysicsDetail {
// A contact solved after the joint rows can consume more than the remaining
// hinge travel. Solve only that excess, at the current pair of poses. The
// admissible speed interval contains zero even outside a stop: correction of
// existing position error belongs to split projection, never kinetic energy.
inline bool FinishHingeStop(JointState& state, RigidBody& a, RigidBody& b,
                            glm::vec3& projectionA, glm::vec3& projectionB, float remaining) {
    const auto& j = state.settings;
    const auto frame = glm::mat3_cast(glm::normalize(a.orientation) * glm::normalize(j.frameA));
    const auto axis = frame[0];
    const auto y = glm::normalize(b.orientation) * glm::normalize(j.frameB) * glm::vec3(0,1,0);
    const float q = std::atan2(glm::dot(axis, glm::cross(frame[1], y)), glm::dot(frame[1], y));
    const float lower = std::min(0.f, (j.lower - q) / remaining);
    const float upper = std::max(0.f, (j.upper - q) / remaining);
    const auto correction = [&](float v) { return std::clamp(v, lower, upper) - v; };
    const float speed = glm::dot(axis, b.angularVelocity - a.angularVelocity);
    const float physical = correction(speed);
    const float split = correction(speed + physical + glm::dot(axis, projectionB - projectionA));
    if (!physical && !split)
        return false;
    const auto wa = a.ResponseInertiaWorld() * axis;
    const auto wb = b.ResponseInertiaWorld() * axis;
    const float inverseMass = glm::dot(axis, wa + wb);
    if (!(inverseMass > 0))
        return false;
    const float impulse = physical / inverseMass;
    a.angularVelocity -= wa * impulse;
    b.angularVelocity += wb * impulse;
    state.reactionAngularImpulse -= axis * impulse;
    projectionA -= wa * (split / inverseMass);
    projectionB += wb * (split / inverseMass);
    return true;
}
} // namespace JudasPhysicsDetail
