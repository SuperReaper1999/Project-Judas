#pragma once

#include "RigidBody.h"

namespace JudasRigidRotation {
struct DriftState {
    glm::dmat3 inverseInertia;
    glm::dmat3 rotation;
    glm::dvec3 momentum;
    glm::vec3 velocity;
    double tolerance = 0;
    bool active = false;
};

DriftState PrepareDrift(const glm::mat3& inverseInertia, const glm::quat& orientation,
                        const glm::vec3& velocity);
bool TryDrift(const DriftState& state, float duration, glm::vec3& generator);
}
