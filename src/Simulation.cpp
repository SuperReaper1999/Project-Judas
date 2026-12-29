#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
#include "physics/ChallengerImpact.h"
#include "physics/ChallengerHullClock.h"
#include <cstdlib>
#include <cstring>
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
#include "PerformanceProfiler.h"
#include "PhysicsDebugClock.h"
#include "Simulation.h"

#include <chrono>
#include <stdexcept>
#include <vector>

#include "CelestialGravity.h"
#include "CoarseSimulation.h"
#include "RuntimeWorld.h"
#include "Window.h"

namespace {
using Clock = PhysicsDebugClock;

double MillisecondsSince(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

void StepWorld(RuntimeWorld& world, const InputSystem& input,
               float fixedDeltaTime, FixedStepMeasurements* measurements) {
    JUDAS_PROFILE_SCOPE("Simulation systems");
    ProfileFixedStep profileFixedStep(fixedDeltaTime);
    // A replica world has no second authoritative physics solver. Scripts may
    // submit input and update presentation; remote resolved state is published
    // through the session's explicit snapshot path.
    if (world.NetworkClient()) {
        // Capture a replica step before invoking scripts. Closing the session
        // inside that callback resumes ordinary physics on the next step; it
        // cannot integrate a restored offline body midway through this one.
        world.CommitOrigin();
        world.NetworkBeforeFixed(fixedDeltaTime);
        world.FixedScripts(&input, fixedDeltaTime);
        // Fixed callbacks still own a local fixed clock; suppressing duplicate
        // physics must not freeze time.elapsed for replica scripts. This is
        // not a synchronized server clock.
        world.AdvanceSimulationTime(fixedDeltaTime);
        world.NetworkAfterFixed(fixedDeltaTime);
        return;
    }
    world.CommitOrigin();
    world.UpdateNavigation(fixedDeltaTime);
    world.NetworkBeforeFixed(fixedDeltaTime);
    world.FixedScripts(&input,fixedDeltaTime);
    // Joining is legal from a fixed callback (including its first start/restore
    // callback). Do not run a duplicate local solver merely because the role
    // was offline when this step began. Callbacks and the local clock still
    // advance exactly once.
    if (world.NetworkClient()) {
        world.AdvanceSimulationTime(fixedDeltaTime);
        world.NetworkAfterFixed(fixedDeltaTime);
        return;
    }
    world.UpdateWeather(fixedDeltaTime);
    // Only opted-in M70 instances advance references before dynamics. Legacy
    // animation stays in its established post-physics phase.
    world.UpdateCharacters(fixedDeltaTime,true,false);
    world.PrepareAnimationReferences(fixedDeltaTime);
    world.PreparePhysicalAnimations(fixedDeltaTime);
    world.PreparePhysicalBalances(fixedDeltaTime);
    PhysicsWorld& physics = world.Physics();
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
    ChallengerImpact::Session challenger{};
    if(const char* mode=std::getenv("JUDAS_CHALLENGER_MODE"); mode && !std::getenv("JUDAS_CHALLENGER_HULL")) {
        const auto* barrier=world.RuntimeDefinition(10100);
        const auto* chassis=world.RuntimeDefinition(3);
        if(barrier && chassis && barrier->name=="Full impact wall" &&
           chassis->name=="Deforming vehicle") {
            challenger.wall=world.RuntimeBody(10100);
            static thread_local ChallengerImpact::History history;
            if(!ChallengerImpact::Same(history.wall,challenger.wall)) {
                history={};
                history.wall=challenger.wall;
            }
            challenger.history=&history;
            challenger.material=mode && (std::strcmp(mode,"crumple")==0 || std::strcmp(mode,"reject")==0);
            challenger.forceReject=mode && std::strcmp(mode,"reject")==0;

            for(unsigned i=0;i<challenger.sections.size();++i) {
                challenger.sections[i]=world.RuntimeBody(world.FracturePartEntity(3,i));
                if(challenger.sections[i].IsValid())challenger.count=i+1;
            }
        }
    }
    struct ClearChallenger {
        ~ClearChallenger(){ChallengerImpact::active=nullptr;}
    } clearChallenger;
    if(challenger.count)ChallengerImpact::active=&challenger;
#endif // JUDAS_EXPERIMENTAL_CHALLENGER
    const GravityField& gravity = world.Gravity();
    world.PrepareDeformableMechanics();
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
    ChallengerHullClock hullClock;
    struct RestoreHullClock {
        ChallengerHullClock* previous;
        ~RestoreHullClock(){ChallengerHullClock::active=previous;}
    } restoreHullClock{ChallengerHullClock::active};
    if (std::getenv("JUDAS_CHALLENGER_HULL_CLOCK") && world.UsesSharedFractureChassis(3)) {
        hullClock.physics=&physics;
        hullClock.chassis=world.RuntimeBody(world.FracturePartEntity(3,0));
        hullClock.barrier=world.RuntimeBody(10100);
        for (unsigned i=0; i<hullClock.plastic.restHalfDepth.size(); ++i)
            hullClock.plastic.restHalfDepth[i]=world.SharedFractureRestHalfDepth(3,i);
        const char* mode=std::getenv("JUDAS_CHALLENGER_HULL");
        const bool parking=mode && std::strcmp(mode,"parking")==0;
        if (parking || (mode && std::strcmp(mode,"parking-rigid")==0))
            hullClock.plastic.UseParkingBuffer();
        hullClock.forceReject=mode && std::strcmp(mode,"reject")==0;
        hullClock.material=parking || hullClock.forceReject || (mode && std::strcmp(mode,"crumple")==0);
        hullClock.trace=std::getenv("JUDAS_CHALLENGER_CLOCK_TRACE")!=nullptr;
        hullClock.advance=[&](float seconds,float interval){world.AdvanceChallengerHullClock(seconds,interval);};
        hullClock.stage=[&](const auto& solve){return world.StageChallengerHullClock(solve);};
        if (hullClock.chassis.IsValid()) ChallengerHullClock::active=&hullClock;
    }
#endif
    const bool coupledMaterials=world.BeginDeformableStep();
    PrepareDynamicBodiesForStep(world.DynamicBodies(), gravity, physics, fixedDeltaTime,
                                BodyHandle{},[&world](size_t slot,glm::vec3 position){
                                    return world.SampleEntityGravity(world.DynamicVisuals()[slot].id,position);
                                });
    world.Celestial().ApplyForces(physics, fixedDeltaTime);
    // Cross-fidelity forces use the same pre-step geometry and one shared
    // force per pair; the coarse velocity kick precedes both pose advances.
    ApplyCoarseCelestialForces(world, fixedDeltaTime);


    const auto waterStart = measurements && measurements->measureFluid ? Clock::now() : Clock::time_point{};
    world.UpdateGridWater(fixedDeltaTime);
    if(measurements && measurements->measureFluid) {
        measurements->fluidMilliseconds=MillisecondsSince(waterStart);
        measurements->fluidMeasured=true;
    }
    // Mechanical sources advance once; wheel contacts then feed their actual
    // axle load back into the same rotational network before rigid integration.
    if(world.HasVehicleMechanics()) {
        world.BeginVehicleStep(fixedDeltaTime);
        auto coupling=PhysicsWorld::VelocityCoupling::ForEachSubstep(4,
            [&](const auto& interval){world.SolveVehicleSubstep(interval);world.AdvanceDeformablesSubstep(interval);},
            [&](const auto& interval){world.CompleteVehicleSubstep(interval);world.PublishPowertrainConnections();});
        physics.Step(fixedDeltaTime,&coupling);
    }else {
        world.UpdatePowertrains(fixedDeltaTime);
        world.UpdateWheels(fixedDeltaTime);
        world.ResolvePowertrainLoads(fixedDeltaTime);
        // MK2 owns chronological integration. Material substeps/iterations are
        // local accuracy budgets, never whole-world time or rigid solve budgets.
        if(coupledMaterials){auto phase=PhysicsWorld::VelocityCoupling::ForEachSubstep(1,[&](const auto& interval){world.AdvanceDeformablesSubstep(interval);});physics.Step(fixedDeltaTime,&phase);}
        else physics.Step(fixedDeltaTime);
    }

#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
#else // JUDAS_EXPERIMENTAL_CHALLENGER

#endif // JUDAS_EXPERIMENTAL_CHALLENGER
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
    if (ChallengerHullClock::active==&hullClock && hullClock.chassis.IsValid() &&
        std::abs(hullClock.seconds-double(fixedDeltaTime))>1e-7)
        throw std::logic_error("Challenger native clock omitted or duplicated elapsed time");
    if (hullClock.arrivalSplits && hullClock.trace)
        std::fprintf(stderr,"HULL-CLOCK span=%.9f expected=%.9f pieces=%u splits=%u\n",
            hullClock.seconds,double(fixedDeltaTime),hullClock.intervals,hullClock.arrivalSplits);
#endif
    if (!world.Combustibles().empty()) {
        const auto start = measurements && measurements->measureFire ? Clock::now() : Clock::time_point{};
        world.Combustion().Step(fixedDeltaTime, physics,
                                world.GetAtmosphere() ? &world.GetAtmosphere()->field : nullptr,
                                world.GetAtmosphere() ? world.GetAtmosphere()->frame : ReferenceFrame{},
                                nullptr);
        if (measurements && measurements->measureFire) {
            measurements->fireMilliseconds = MillisecondsSince(start);
            measurements->fireMeasured = true;
        }
    }

    // Milestone 29: reduced-fidelity entities advance from their records,
    // never through PhysicsWorld.
    StepCoarseEntities(world, fixedDeltaTime);

    world.UpdateCharacters(fixedDeltaTime,false,true);
    SyncDynamicBodiesFromPhysics(world.DynamicBodies(), physics);
    world.PublishWheels();
    world.PublishPowertrains(fixedDeltaTime);
    world.UpdateAnimations(fixedDeltaTime);
    world.UpdateSpriteAnimations(fixedDeltaTime);
    world.UpdateRagdolls(fixedDeltaTime);
    world.UpdateSockets();
    world.UpdateHair(fixedDeltaTime);
    physics.DebugPoint(PhysicsWorld::DebugPhase::DeformableBegin);
    world.UpdateDeformables(fixedDeltaTime);
    physics.DebugPoint(PhysicsWorld::DebugPhase::DeformableEnd);
    // Damage commits after material solving. Refresh only physical continuity;
    // do not advance shaft angles or repeat the mechanical impulse solve.
    world.PublishPowertrainConnections();
    world.UpdateVisualParticles(fixedDeltaTime);
    world.AdvanceSimulationTime(fixedDeltaTime);

    world.DispatchPhysicsEvents(&input,fixedDeltaTime);
    world.DispatchDeformableEvents();
    if(world.Scripts())world.Scripts()->DrainSignals(&input,fixedDeltaTime,false);
    world.NetworkAfterFixed(fixedDeltaTime);

    // Milestone 29: the scene's fidelity policy runs last, over the settled
    // step, with gameplay's pins (a held object, the player's support) kept
    // Full whatever the policy says.
    if (world.GetFidelityPolicy()) {
        FidelityPolicyContext context;
        context.focus = world.view ? world.view->pose.position : glm::vec3(0);
        context.simulationTimeSeconds = world.SimulationTimeSeconds();
        world.EvaluateFidelityPolicy(context, {});
    }
}

}  // namespace

void StepPlayedWorld(RuntimeWorld& world, const Window& window, float fixedDeltaTime,
                     FixedStepMeasurements* measurements) {
    StepWorld(world, window.Input(), fixedDeltaTime, measurements);
}

void StepAuthoritativeWorld(RuntimeWorld& world, const InputSystem& input, float fixedDeltaTime,
                            FixedStepMeasurements* measurements) {
    StepWorld(world, input, fixedDeltaTime, measurements);
}
