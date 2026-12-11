#include "RuntimeWorld.h"
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
#include "physics/ChallengerHullClock.h"
#endif
#include "PerformanceProfiler.h"

#include <algorithm>
#include <tuple>

void RuntimeWorld::PrepareWheelInterval(float dt) {
    JUDAS_PROFILE_SCOPE("Vehicle contact preparation");
    m_vehicleWheels.clear();
    for(auto id:m_wheelOwners)if(auto* wheel=RuntimeWheel(id)) {
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
        const auto* clock=ChallengerHullClock::active;
        if (clock && clock->physics==&m_physics && wheel->settings.chassis==3) continue;
#endif
        m_vehicleWheels.push_back(id);
    }
    JUDAS_PROFILE_COUNTER("Vehicle contact intervals",1,ProfileCounterMode::Sum);
    JUDAS_PROFILE_COUNTER("Wheel instances",double(m_vehicleWheels.size()),ProfileCounterMode::Latest);
    // A physical layout, not component creation order, supplies the initial
    // sweep order. Iterative forward/reverse sweeps then converge the coupled
    // response; ordering is not a substitute for convergence.
    std::sort(m_vehicleWheels.begin(),m_vehicleWheels.end(),[&](auto a,auto b) {
        const auto& x=m_wheels.at(a).settings;const auto& y=m_wheels.at(b).settings;
        return std::tie(x.chassis,x.part,x.mount.x,x.mount.y,x.mount.z,x.radius,x.width)<
               std::tie(y.chassis,y.part,y.mount.x,y.mount.y,y.mount.z,y.radius,y.width);
    });
    for(auto id:m_vehicleWheels) {
        auto& wheel=m_wheels.at(id);
        wheel.PrepareInterval(m_physics,RuntimeBody(WheelChassisEntity(wheel.settings)),dt);
    }
}

void RuntimeWorld::SolveWheelInterval() {
    JUDAS_PROFILE_SCOPE("Vehicle suspension and tyres");
    for(auto id:m_vehicleWheels)m_wheels.at(id).SolveIteration(m_physics);
    for(auto it=m_vehicleWheels.rbegin();it!=m_vehicleWheels.rend();++it)
        m_wheels.at(*it).SolveIteration(m_physics);
}

void RuntimeWorld::FinishWheelInterval() {
    std::vector<PhysicsWorld::ConstraintSupport> support;
    support.reserve(m_vehicleWheels.size());
    for(auto id:m_vehicleWheels) {
        auto& wheel=m_wheels.at(id);
        wheel.FinishInterval(m_physics);
        if(wheel.HasSleepSupport())support.push_back({
            RuntimeBody(WheelChassisEntity(wheel.settings)),wheel.state.body,
            wheel.QuietSupport(m_physics)});
    }
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
    if (const auto* clock=ChallengerHullClock::active;clock && clock->physics==&m_physics)
        for (auto id:m_wheelOwners)
            if (auto* wheel=RuntimeWheel(id);wheel && wheel->settings.chassis==3 && wheel->HasSleepSupport())
                support.push_back({clock->chassis,wheel->state.body,wheel->QuietSupport(m_physics)});
#endif
    m_physics.SetConstraintSupports(std::move(support));
}

void RuntimeWorld::BeginVehicleStep(float dt) {
    m_vehicleStep=dt;m_vehicleClock=0;m_vehicleNext=0;
    m_vehicleInterval=0;m_vehicleIntervalOpen=false;
    for(auto id:m_wheelOwners)if(auto* wheel=RuntimeWheel(id))wheel->previous=wheel->state;
}

void RuntimeWorld::SolveVehicleSubstep(const PhysicsWorld::VelocityCoupling::Substep& context) {
    if(context.iteration>=4)return;
    if(!m_vehicleIntervalOpen) {
        // Vehicle time belongs to the fixed step and native chronology, not
        // to an unrelated finite material's extra structural subdivisions.
        m_vehicleInterval=m_vehicleStep/float(context.count);
        m_vehicleNext=m_vehicleClock+m_vehicleInterval;
        UpdatePowertrains(m_vehicleInterval);
        PrepareWheelInterval(m_vehicleInterval);
        m_vehicleIntervalOpen=true;
    }
    SolveWheelInterval();
    ResolvePowertrainLoads(m_vehicleInterval);
}

void RuntimeWorld::CompleteVehicleSubstep(const PhysicsWorld::VelocityCoupling::Substep& context) {
    m_vehicleClock+=context.deltaTime;
    if(m_vehicleIntervalOpen&&m_vehicleClock+1e-6*m_vehicleStep>=m_vehicleNext) {
        FinishWheelInterval();m_vehicleIntervalOpen=false;
    }
}


#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
void RuntimeWorld::AdvanceChallengerHullClock(float seconds,float nativeInterval) {
    auto* clock=ChallengerHullClock::active;
    if (!clock || clock->physics!=&m_physics || !clock->advancing || !(seconds>0)) return;
    clock->biasInterval=nativeInterval;
    std::array<WheelInstance*,4> wheels{};
    unsigned count=0;
    for (auto id:m_wheelOwners) {
        const auto* def=RuntimeDefinition(id);
        if (!def || !def->wheel || def->wheel->chassis!=3) continue;
        if (count==wheels.size()) throw std::logic_error("unsupported Challenger wheel count");
        wheels[count++]=RuntimeWheel(id);
    }
    // The native clock supplied this elapsed span exactly once. Both the
    // motor effort and wheel rows use it, including a short arrival prefix.
    const bool audit=clock->trace && clock->trialBonnet;
    const auto before=audit?glm::dvec3(m_physics.GetLinearVelocity(clock->chassis)):glm::dvec3(0);
    UpdatePowertrains(seconds);
    for (unsigned i=0;i<count;++i) wheels[i]->PrepareInterval(m_physics,clock->chassis,seconds);
    for (unsigned iteration=0;iteration<4;++iteration) {
        for (unsigned i=0;i<count;++i) wheels[i]->SolveIteration(m_physics);
        for (unsigned i=count;i>0;--i) wheels[i-1]->SolveIteration(m_physics);
        ResolvePowertrainLoads(seconds);
    }
    for (unsigned i=0;i<count;++i) wheels[i]->FinishInterval(m_physics);
    if (!audit) {
        AdvanceChallengerBonnet(seconds,nativeInterval);
        return;
    }
    const double mass=m_physics.GetMass(clock->chassis);
    const glm::dvec3 afterWheel(m_physics.GetLinearVelocity(clock->chassis));
    const glm::dvec3 angularBefore(m_physics.GetAngularVelocity(clock->chassis));
    glm::dvec3 tread(0);
    unsigned staticContacts=0;
    for (unsigned i=0;i<count;++i) {
        tread+=wheels[i]->ChassisTreadImpulse();
        if (wheels[i]->state.contact && !m_physics.IsDynamicBody(wheels[i]->state.body) &&
            !m_physics.IsKinematicBody(wheels[i]->state.body)) ++staticContacts;
    }
    clock->mountImpulse=clock->mountAngularImpulse=glm::dvec3(0);
    clock->panelContactImpulse=clock->panelContactAngularImpulse=glm::dvec3(0);
    AdvanceChallengerBonnet(seconds,nativeInterval);
    const glm::dvec3 afterMount(m_physics.GetLinearVelocity(clock->chassis));
    const auto angularDelta=glm::dmat3(m_physics.GetInertiaWorld(clock->chassis))*
        (glm::dvec3(m_physics.GetAngularVelocity(clock->chassis))-angularBefore);
    std::fprintf(stderr,"HULL-SUPPORT dt=%.9f static_contacts=%u tread_Ns=%.8f tread_error_Ns=%.8f "
        "mount_Ns=%.8f panel_contact_Ns=%.8f bonnet_error_Ns=%.8f bonnet_error_Nms=%.8f after_wheels_vz=%.8f after_bonnet_vz=%.8f\n",
        double(seconds),staticContacts,glm::length(tread),glm::length(mass*(afterWheel-before)-tread),
        glm::length(clock->mountImpulse),glm::length(clock->panelContactImpulse),
        glm::length(mass*(afterMount-afterWheel)-clock->mountImpulse-clock->panelContactImpulse),
        glm::length(angularDelta-clock->mountAngularImpulse-clock->panelContactAngularImpulse),afterWheel.z,afterMount.z);
}

std::function<void()> RuntimeWorld::StageChallengerHullClock(const std::function<bool()>& solve) {
    auto* clock=ChallengerHullClock::active;
    const auto bonnet=m_deformables.find(9);
    const auto train=m_powertrains.find(3);
    if (!clock || !clock->advancing || bonnet==m_deformables.end() ||
        train==m_powertrains.end()) return {};
    const auto& panel=bonnet->second.simulation;
    if (!panel.PhysicalStepActive() || !panel.asset || panel.positions.size()>4096 ||
        panel.asset->triangles.size()>8192 || panel.settings.attachments.size()>8)
        return {};
    if (clock->trace)
        std::fprintf(stderr,"HULL-PANEL-BOUND nodes=%zu triangles=%zu mounts=%zu\n",
            panel.positions.size(),panel.asset->triangles.size(),panel.settings.attachments.size());
    struct State {
        std::vector<std::pair<EntityId,WheelInstance>> wheels;
        PowertrainInstance powertrain;
        DeformableInstance bonnet;
        std::vector<DeformableTarget> targets;
    };
    const auto pending=std::make_shared<State>();
    pending->powertrain=train->second;
    pending->bonnet=bonnet->second.simulation.CopyChronologicalTrial();
    pending->targets=bonnet->second.targets;
    for (auto id:m_wheelOwners) {
        const auto* definition=RuntimeDefinition(id);
        if (!definition || !definition->wheel || definition->wheel->chassis!=3) continue;
        const auto found=m_wheels.find(id);
        if (found==m_wheels.end() || pending->wheels.size()==4) return {};
        pending->wheels.emplace_back(id,found->second);
    }
    if (pending->wheels.size()!=4 || !pending->bonnet.PhysicalStepActive()) return {};
    struct Reset {
        ChallengerHullClock& clock;
        ~Reset(){
            clock.trialWheel={};
            clock.trialPowertrain=nullptr;
            clock.trialBonnet=nullptr;
            clock.trialTargets=nullptr;
        }
    } reset{*clock};
    clock->trialWheel=[&](EntityId id)->WheelInstance* {
        for (auto& item:pending->wheels) if (item.first==id) return &item.second;
        return nullptr;
    };
    clock->trialPowertrain=&pending->powertrain;
    clock->trialBonnet=&pending->bonnet;
    clock->trialTargets=&pending->targets;
    if (!solve()) return {};
    clock->wheelsSupported=clock->mountsActive=0;
    clock->normalLoad=clock->mountForce=0;
    for (const auto& item:pending->wheels) if (item.second.HasSleepSupport()) {
        ++clock->wheelsSupported;
        clock->normalLoad+=item.second.state.normalForce;
    }
    for (unsigned i=0;i<pending->bonnet.settings.attachments.size();++i)
        if (pending->bonnet.settings.attachments[i].enabled && !pending->bonnet.released[i]) {
            ++clock->mountsActive;
            clock->mountForce+=glm::length(pending->bonnet.attachmentState[i].force);
        }
    return [this,pending]() noexcept {
        for (auto& item:pending->wheels) m_wheels.at(item.first)=std::move(item.second);
        m_powertrains.at(3)=std::move(pending->powertrain);
        auto& record=m_deformables.at(9);
        record.simulation=std::move(pending->bonnet);
        record.targets=std::move(pending->targets);
    };
}
#endif
