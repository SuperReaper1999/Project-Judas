#pragma once
#include "PhysicsWorld.h"
#include "vehicles/WheelConstraintState.h"
#include "vehicles/WheelContactCache.h"
#include <string>

// A suspension mount belongs to an ordinary dynamic body. The component's
// owner is a separate visual entity; no vehicle count, drivetrain or input
// policy is implied. All axes below are mount-local, never world-up.
struct WheelSettings {
    bool enabled=true;
    uint64_t chassis=0;
    std::string part; // Optional stable rigid-fracture part key; chassis then identifies its owner.
    glm::vec3 mount{0};
    glm::quat orientation{1,0,0,0}; // down -Y, axle +X, forward -Z
    float radius=.35f, width=.22f, minLength=.1f, restLength=.35f, maxLength=.6f;
    float springStiffness=20000, damping=2200, spinInertia=1;
    float reboundRatio=1;
    // Dimensionless load-scaled shear stiffness versus slip ratio/angle.
    // Low-speed static contact remains a sticking constraint, not a creep force.
    float longitudinalStiffness=12, lateralStiffness=10;
    float friction=1, rollingResistance=.02f; // resistance coefficient: torque = coefficient * load * radius
    unsigned collisionLayer=0;
    CategoryMask collisionMask=kAllCategories, requiredTags=0, excludedTags=0;
    // Signed metres along mount-local forward to an optional lower-belt contact sample.
    // Zero uses only the standard wheel tread.
    float beltSampleOffset=0;
};
struct WheelCommand {
    float driveTorque=0, brakeTorque=0, steeringAngle=0; // N m, N m, radians
};
struct WheelState {
    bool available=false, contact=false;
    BodyHandle body;
    glm::vec3 point{0}, normal{0}, groundVelocity{0}, center{0};
    glm::quat rotation{1,0,0,0};
    float length=0, normalForce=0, angularVelocity=0, angle=0;
    float longitudinalSlip=0, lateralSlip=0, longitudinalImpulse=0, lateralImpulse=0;
    bool initialOverlap=false;
    bool sleeping=false;
    float slipRatio=0, slipAngle=0, gripUtilization=0;
    std::string diagnostic;
};
bool ValidateWheelSettings(const WheelSettings&,std::string& error);
bool ValidateWheelCommand(const WheelCommand&,std::string& error);

// Independently evaluated spinning DOF + compliant unilateral contact. Tyre
// impulses are limited by the suspension load and react on dynamic ground.
// The visual pose is a result, not a source of collision or chassis motion.
class WheelInstance {
public:
    WheelSettings settings;
    WheelCommand command;
    WheelState state;
    WheelState previous;
    void Step(PhysicsWorld&,BodyHandle chassis,float dt);
    void PrepareInterval(PhysicsWorld&,BodyHandle chassis,float dt);
    void SolveIteration(PhysicsWorld&);
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
    // Value-owned response scratch for a prepared wheel at the same pose.
    // Publication and revalidation at a different physical time are owner work.
    struct TrialIteration {
        struct Body {
            BodyHandle handle;
            glm::vec3 center{0}, linear{0}, angular{0};
            float inverseMass=0;
            glm::mat3 inverseInertia{0};
        };
        Body chassis, ground;
        WheelState state;
        JudasVehicles::WheelConstraintState constraints;
    };
    bool BeginTrialIteration(TrialIteration&) const;
    float SolveTrialIteration(TrialIteration&) const;
    void PublishTrialIteration(TrialIteration&) noexcept;
    glm::dvec3 ChassisTreadImpulse() const {
        return glm::dvec3(solve.normal.direction)*double(solve.normalImpulse+solve.stopImpulse)+
               glm::dvec3(solve.longitudinal.direction)*double(solve.longImpulse)+
               glm::dvec3(solve.lateral.direction)*double(solve.lateralImpulse);
    }
#endif
    void FinishInterval(PhysicsWorld&);
    bool HasSleepSupport() const;
    bool QuietSupport(const PhysicsWorld&) const;
    void Publish(PhysicsWorld&,BodyHandle chassis);
    // Only durable command/spin/travel state is archived. Contact handles and
    // broadphase scratch are reconstructed from authoritative geometry.
    void Persist(class SaveArchive&);
private:
    std::vector<BodyHandle> candidates;
    JudasVehicles::WheelConstraintState solve;
    JudasVehicles::WheelContactCache contactCache;
};
