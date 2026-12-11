#pragma once

#include "PhysicsHandles.h"
#include "Mk2PlasticMaterial.h"
#include <glm/vec3.hpp>
#include <functional>
#include <array>
#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <vector>

class PhysicsWorld;
class WheelInstance;
class PowertrainInstance;
class DeformableInstance;
struct DeformableTarget;


// The private single-chassis Crash Yard owns these participants on MK2's
// chronological clock. The legacy lab and ordinary worlds never bind this.
struct ChallengerHullClock {
    PhysicsWorld* physics=nullptr;
    BodyHandle chassis, barrier;
    bool material=false, forceReject=false, trace=false;
    bool materialPublished=false, proposalStarted=false;
    Mk2PlasticMaterial plastic;
    glm::dvec3 mountImpulse{0},mountAngularImpulse{0};
    unsigned wheelsSupported=0, mountsActive=0;
    double normalLoad=0, mountForce=0;
    bool advancing=false;
    std::function<void(float,float)> advance; // duration, nested native interval
    // The owner returns a prepared publication only after advancing value
    // copies of its interval state. Destroying it is a complete rejection.
    std::function<std::function<void()>(const std::function<bool()>&)> stage;
    std::function<WheelInstance*(std::uint64_t)> trialWheel;
    PowertrainInstance* trialPowertrain=nullptr;
    DeformableInstance* trialBonnet=nullptr;
    std::vector<DeformableTarget>* trialTargets=nullptr;
    struct RejectedMaterial : std::runtime_error {
        using std::runtime_error::runtime_error;
    };
    struct UnsupportedReaction : std::runtime_error {
        UnsupportedReaction():std::runtime_error("Challenger trial reached an unowned dynamic body"){}
    };
    unsigned intervals=0, arrivalSplits=0;
    double seconds=0;
    float biasInterval=0;
    glm::dvec3 panelContactImpulse{0},panelContactAngularImpulse{0};
    inline static thread_local ChallengerHullClock* active=nullptr;
};
