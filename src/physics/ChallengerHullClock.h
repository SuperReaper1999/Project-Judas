#pragma once

#include "PhysicsHandles.h"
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
    std::array<double,2> restHalfDepth{};
    static constexpr double clearance=.00010;
    static constexpr double initialApproach=12.;
    static constexpr double minimumApproach=2.;
    static constexpr double maximumApproach=36.;
    double RemainingStroke(unsigned index, double halfDepth) const {
        // The forward crush sections can compact to one quarter of their
        // authored depth. The rear sections and chassis mass owner stay intact.
        return 2*(halfDepth-.25*restHalfDepth[index]);
    }
    double CrushLoad(unsigned index, double halfDepth, double additionalStroke=0) const {
        // Effective fixture force curve: a progressive fold plateau followed
        // by densification as the remaining collapsible volume closes.
        const double capacity=1.5*restHalfDepth[index];
        const double strain=(capacity-RemainingStroke(index,halfDepth)+additionalStroke)/capacity;
        const double densification=std::clamp((strain-.40)/.60,0.,1.);
        return 450000.*(1.+5.*densification*densification);
    }
    bool HasCrushed(unsigned index,double halfDepth) const {
        return restHalfDepth[index]-halfDepth>1e-6;
    }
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
