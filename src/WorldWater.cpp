#include "RuntimeWorld.h"
#include "planet/PlanetGeography.h"
#include "PlanetTiles.h"
#include "Project.h"
#include "NetworkSession.h"
#include "fluid/GameWaterRuntime.h"
#include <stdexcept>

void RuntimeWorld::ConfigureProject(const ProjectSettings& project) {
    if (IsBuilt()) throw std::logic_error("Project settings require a fresh world; restart Play");
    m_advancedFluids=project.advancedFluidDynamics;
    m_basicWaterEnabled=project.basicWater;
    m_waterSwimming=project.waterSwimming;
    audioGroups=project.audio;
}
// ScriptObjects supplies the save snapshot. The entity record also needs the
// same definition for component lifetime and gameplay queries.
bool RuntimeWorld::CreateBasicWater(EntityId id,const BasicWaterSettings& settings){
    const auto* d=RuntimeDefinition(id);
    std::string error;
    if(!m_basicWaterEnabled || (m_network && m_network->Active()) || !d || !IsPublished(id) ||
       d->basicWater || d->fluidVolume || d->parent || d->transform.scale!=glm::vec3(1) ||
       !settings.footprint.empty() || !ValidateBasicWater(settings,error))return false;
    auto& definition=m_scriptDefinitions.at(id);
    auto* record=FindEntity(id);
    if(!m_basicWaterOwners.insert(id).second)return false;
    definition.basicWater=settings;
    if(record)record->definition.basicWater=settings;
    return true;
}

bool RuntimeWorld::RemoveBasicWater(EntityId id){
    if(PlanetGeography::Find(m_planets,id))return false;
    const auto* d=RuntimeDefinition(id);
    if(!d || !d->basicWater || !IsPublished(id) || (m_network && m_network->Active()))return false;
    m_scriptDefinitions.at(id).basicWater.reset();
    if(auto* record=FindEntity(id))record->definition.basicWater.reset();
    m_basicWaterOwners.erase(id);
    return true;
}

bool RuntimeWorld::SetBasicWater(EntityId id,const BasicWaterSettings& settings){
    const auto* definition=RuntimeDefinition(id);
    std::string error;
    if(!definition||!definition->basicWater||!ValidateBasicWater(settings,error))return false;
    if(auto *p=PlanetGeography::Find(m_planets,id);p &&
       (p->halfExtents!=settings.halfExtents || p->footprint!=settings.footprint ||
        (p->ocean && (settings.flow!=glm::vec3(0) || settings.waveAmplitude))))return false;
    m_scriptDefinitions.at(id).basicWater=settings;
    if(auto* record=FindEntity(id);record&&record->definition.basicWater)
        record->definition.basicWater=settings;
    return true;
}

std::vector<BasicWaterInstance> RuntimeWorld::BasicWaters(float alpha) const {
    std::vector<BasicWaterInstance> result;
    if (!m_basicWaterEnabled) return result;
    result.reserve(m_basicWaterOwners.size());
    for (auto id:m_basicWaterOwners) {
        const auto* definition=RuntimeDefinition(id);
        if (!definition || !definition->basicWater || !definition->basicWater->enabled || !IsPublished(id)) continue;
        const auto pose=PresentedTransform(id,definition->transform,alpha);
        result.push_back({*definition->basicWater,pose.position,pose.rotation,id});
        for(const auto &[host,planet]:m_planets) {
            const auto &s=planet->surface.settings;
            const auto *p=PlanetGeography::Find(s,id);
            if(!p || !p->ocean)continue;
            result.back().oceanRadius=s.radius+p->frame.altitude;
            result.back().oceanCenter=s.center-m_settings.worldOrigin;
            break;
        }
    }
    return result;
}
BasicWaterSample RuntimeWorld::SampleWater(glm::vec3 center,glm::vec3 up,float halfHeight,float radius) const {
    if (!m_waterSwimming) return {};
    auto result=SampleBasicWater(BasicWaters(),center,up,halfHeight,radius);
    if(m_gridWater){auto grid=m_gridWater->Sample(center,up,halfHeight,radius);
        if(grid.immersion>result.immersion)result=grid;}
    return result;
}
