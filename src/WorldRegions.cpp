#include "PlanetTiles.h"
#include "RuntimeWorld.h"
#include "ResourceManager.h"
#include "RadicalGravity.h"
#include "UniformGravity.h"
#include "OrientedGravityVolume.h"
#include "FaithfulGravity.h"
#include "SphericalVolume.h"
#include "SaveArchive.h"
#include <algorithm>
#include <limits>
bool RuntimeWorld::StageRegionObject(const SceneObject& definition,const SceneObject& local,std::string& error,const std::string& stableIdentity,TerrainV2::PreparedAsset* terrain) {
    if(FindEntity(definition.id)){error="duplicate staged identity";return false;}
    m_regionPending.insert(definition.id);
    if(definition.audioEmitter||definition.audioZone)m_audioIdentities[definition.id]=stableIdentity;
    auto stage=definition;stage.gravity.reset(); // globally routed only at publication
    // Kinematic initialization uses the public body's normal validation while
    // this actor is private. Capture intent before the staging disable retires
    // it; no callback, step or publication runs in this owner-thread scope.
    if(stage.body)stage.body->enabled=stage.body->motion==SceneBodyMotion::Kinematic;
    Scene batch;batch.Settings()=m_settings;batch.Objects().push_back(stage);
    const auto before=m_referencedAssets.size();FidelityPolicyContext context;
    bool ok=AppendSceneObjects(batch,false,context,error,terrain);
    if(ok&&definition.wheel){
        // Registration is bounded per object, so a managed chassis can have
        // entered a reduced representation before its first wheel was staged.
        // Reconstruct through the normal fidelity mechanism while private;
        // the reverse registration order already retains Full at creation.
        const auto chassisId=definition.wheel->chassis;
        if(const auto* chassis=FindEntity(chassisId);chassis&&chassis->definition.body&&
           chassis->lifecycle!=EntityLifecycle::Destroyed&&chassis->fidelity!=SimulationFidelity::Full){
            ok=SetEntityFidelity(chassisId,SimulationFidelity::Full,&error);
            if(ok&&m_regionPending.count(chassisId))m_physics.SetBodyEnabled(m_entityCategories.at(chassisId).body,false);
        }
    }
    if(ok&&stage.body&&stage.body->motion==SceneBodyMotion::Kinematic){
        const auto body=m_entityCategories.at(definition.id).body;
        if(definition.body->enabled){SaveArchive command;m_physics.PersistKinematic(command,body);m_regionKinematicCommands[definition.id]=std::move(command.bytes);}
        m_physics.SetBodyEnabled(body,false);
    }
    m_regionAssets[definition.id]={m_referencedAssets.begin()+before,m_referencedAssets.end()};
    if(!ok){
        // Failed registration must not create an owner/definition stub that a
        // later publication could expose. Retire any partially acquired state
        // through the ordinary regional cleanup path.
        RemoveRegionObject(definition.id);
        return false;
    }
    if(!stage.body||stage.body->motion==SceneBodyMotion::Static){
        EntityRecord e;e.id=definition.id;e.name=definition.name;e.definition=definition;e.authored=false;e.requiresFull=true;
        e.state.position=definition.transform.position;e.state.rotation=glm::normalize(definition.transform.rotation);e.slot=std::numeric_limits<size_t>::max();m_extraEntities.push_back(e);
    }
    if(stage.body)m_physics.SetBodySimulationSuspended(m_entityCategories.at(definition.id).body,true);
    m_scriptDefinitions[definition.id]=definition;
    if(definition.hairGroom)m_hair.try_emplace(definition.id);
    if(auto* e=FindEntity(definition.id))e->definition=definition;
    m_hierarchy.InsertObject(local);
    return ok;
}
void RuntimeWorld::BindRegionCameraReference(EntityId id,EntityId target) {
    if(auto it=m_scriptDefinitions.find(id);it!=m_scriptDefinitions.end()&&it->second.render)it->second.render->textureCamera=target;
    for(auto& r:m_staticRenderables)if(r.id==id){
        r.render.textureCamera=target;
        ExcludeFromStaticVisibility(r);
    }
    for(auto& r:m_dynamicVisuals)if(r.id==id)r.render.textureCamera=target;
}
void RuntimeWorld::HideRegion(const std::vector<EntityId>& ids) {
    auto all=ids;for(auto id:ids)if(auto r=m_deformables.find(id);r!=m_deformables.end()&&r->second.simulation.asset->fracture&&r->second.simulation.asset->fracture->HasMaterials())for(auto child:r->second.rigid.parts)if(child&&FindEntity(child))all.push_back(child);
    for(auto id:all){auto body=RuntimeBody(id);m_physics.SetBodyEnabled(body,false);m_physics.SetBodySimulationSuspended(body,true);m_regionPending.insert(id);}
    if(m_scripts&&std::any_of(all.begin(),all.end(),[&](auto id){return m_scriptOwners.count(id);}))
        m_scripts->InvalidateRuntimeSchedule();
    if(m_runtimeTerrain)m_runtimeTerrain->Synchronize();
}
void RuntimeWorld::PublishRegion(const std::vector<EntityId>& ids) {
    auto all=ids;for(auto id:ids)if(auto r=m_deformables.find(id);r!=m_deformables.end()&&r->second.simulation.asset->fracture&&r->second.simulation.asset->fracture->HasMaterials())for(auto child:r->second.rigid.parts)if(child&&FindEntity(child))all.push_back(child);
    for(auto id:all){
        m_regionPending.erase(id);
        if(auto* e=FindEntity(id))e->requiresFull|=EntityRequiresFull(e->definition)||m_jointParticipants.count(id);
        if(auto* d=RuntimeDefinition(id))if(d->body){
            const auto body=RuntimeBody(id);m_physics.SetBodySimulationSuspended(body,false);m_physics.SetBodyEnabled(body,d->body->enabled);
            if(auto pending=m_regionKinematicCommands.find(id);pending!=m_regionKinematicCommands.end()){
                if(d->body->enabled){SaveArchive command(pending->second);m_physics.PersistKinematic(command,body);command.Finish();}
                m_regionKinematicCommands.erase(pending);
            }
        }
        // Retained motor proxies remain disabled while staged. Restore their
        // authored state before callbacks can observe the published region.
        if(auto* motor=RuntimeCharacter(id))m_physics.SetBodyEnabled(motor->observationBody,motor->settings.enabled);
    }
    for(auto id:ids)if(auto* wheel=RuntimeWheel(id)){const auto chassis=RuntimeBody(WheelChassisEntity(wheel->settings));wheel->state.available=wheel->settings.enabled&&m_physics.IsBodyEnabled(chassis)&&m_physics.IsDynamicBody(chassis);wheel->Publish(m_physics,chassis);wheel->previous=wheel->state;}
    // Mechanical observations become usable at the same atomic publication
    // boundary as their bodies and wheel endpoints; no simulation is advanced.
    PublishPowertrains(0);
    if(m_runtimeTerrain)m_runtimeTerrain->Synchronize();
    for(auto& e:m_audioEmitters)if(std::find(ids.begin(),ids.end(),e.id)!=ids.end())e.wantPlay=e.settings.playOnStart;
    if(m_scripts&&std::any_of(all.begin(),all.end(),[&](auto id){return m_scriptOwners.count(id);}))
        m_scripts->InvalidateRuntimeSchedule();
    ++m_entityVersion;
}
bool RuntimeWorld::RestoreRegionObject(EntityId id,const SceneTransform& transform,const EntityPhysicalState& state,const std::vector<ScriptStateRecord>& scripts,std::string& error,bool resume){
    if(!m_regionPending.count(id)){error="restoration requires a private staged entity";return false;}
    // Owner-thread scope only: no callback or step can observe temporary lookup
    // access. Bodies stay disabled, including a newly constructed motor capsule.
    m_regionPending.erase(id);
    const bool ok=SetRuntimeTransform(id,transform)&&SetEntityState(id,state);
    if(auto* motor=RuntimeCharacter(id))motor->velocity=state.linearVelocity;
    m_physics.SetBodyEnabled(RuntimeBody(id),false);m_regionPending.insert(id);
    if(!ok){error="invalid retained entity state";return false;}
    return RestoreScriptState(scripts,error,resume);
}
bool RuntimeWorld::RegionVisualReady(const std::vector<EntityId>& ids)const {
    if(!m_assets)return true;
    for(auto id:ids)if(auto it=m_regionAssets.find(id);it!=m_regionAssets.end())for(auto& asset:it->second){auto* r=m_assets->Assets()->Find(asset);if(r&&(r->type==AssetType::Audio||r->type==AssetType::AudioEffect))continue;if(m_assets->StateOf(asset)!=ResourceState::Ready)return false;}
    for(auto id:ids)if(auto it=m_renderAssetDemand.find(id);it!=m_renderAssetDemand.end())for(const auto& asset:it->second)if(m_assets->StateOf(asset)!=ResourceState::Ready)return false;
    return true;
}
void RuntimeWorld::EndRegionScripts(const std::vector<EntityId>& ids){if(m_scripts)m_scripts->RemoveEntities(ids);}
void RuntimeWorld::RemoveRegionObject(EntityId id) {
    m_spawnedPrefabs.erase(id);
    if(m_runtimeTerrain)m_runtimeTerrain->Remove(id);
    m_planets.erase(id);m_weather.erase(id);m_weatherResponses.erase(id);
    // Suspension is preflighted by the residency coordinator. In particular,
    // conserved liquids are pinned; destruction's parked-parcel path is not used.
    ReleaseRenderResources(id);
    m_regionPending.insert(id);m_regionKinematicCommands.erase(id);if(m_scripts)m_scripts->RemoveEntities({id});
    if(m_navigation)m_navigation->RemoveSurface(id);
    if(auto it=m_runtimeJoints.find(id);it!=m_runtimeJoints.end()){m_physics.DestroyJoint(it->second);m_runtimeJoints.erase(it);}
    BodyHandle handle;
    if(auto* e=FindEntity(id)) {
        if(e->slot!=std::numeric_limits<size_t>::max()) {
            const auto slot=e->slot;handle=m_dynamicBodies[slot].Handle();if(handle.IsValid())m_physics.DestroyBody(handle);
            m_dynamicBodies.erase(m_dynamicBodies.begin()+slot);m_dynamicVisuals.erase(m_dynamicVisuals.begin()+slot);
            for(auto& other:m_entities)if(other.slot>slot)--other.slot;
            for(auto& c:m_combustibles)if(c.dynamicIndex>slot)--c.dynamicIndex;
        }else if(auto it=m_entityCategories.find(id);it!=m_entityCategories.end()){handle=it->second.body;if(handle.IsValid())m_physics.DestroyBody(handle);}
    } else if(auto it=m_entityCategories.find(id);it!=m_entityCategories.end()) {
        // Static registration can fail after its body was allocated but before
        // the regional EntityRecord exists. The category entry already owns
        // that handle; ordinary rollback must retire it too.
        handle=it->second.body;
        if(handle.IsValid())m_physics.DestroyBody(handle);
    }
    ReleaseEntityAudio(id);m_audioIdentities.erase(id);
    if(m_cameraRenderer)for(auto& c:m_renderCameras)if(c.id==id)m_cameraRenderer->DestroyRenderTarget(c.target);
    if(m_ui)m_ui->RemoveOwner(id);
    auto erase=[&](auto& v){v.erase(std::remove_if(v.begin(),v.end(),[&](const auto& e){return e.id==id;}),v.end());};
    // Regional objects are usually retired in reverse publication order.
    // Popping an indexed tail cannot change any surviving record's position.
    // Recheck after teardown callbacks and fall back for partial registration,
    // mutable access or out-of-order retirement.
    const auto indexed=m_entityIndex.find(id);
    if(m_entityIndexVersion!=~0u && m_entityIndexMainSize==m_entities.size() &&
       m_entityIndexExtraSize==m_extraEntities.size() && !m_extraEntities.empty() &&
       m_extraEntities.back().id==id && indexed!=m_entityIndex.end() &&
       indexed->second.first && indexed->second.second==m_extraEntities.size()-1) {
        m_entityIndex.erase(indexed);
        m_extraEntities.pop_back();
        --m_entityIndexExtraSize;
    } else {
        erase(m_entities);erase(m_extraEntities);m_entityIndexVersion=~0u;
    }
    erase(m_staticBodies);erase(m_staticRenderables);erase(m_staticLights);
    ShutdownParticleEmitter(id);
    erase(m_audioZones);erase(m_audioEmitters);erase(m_particleEmitters);erase(m_renderCameras);
    if(auto character=m_characters.find(id);character!=m_characters.end())m_physics.DestroyBody(character->second.motor.observationBody);
    m_wheels.erase(id);m_wheelOwners.erase(id);RefreshWheelParticipants();
    m_powertrains.erase(id);m_powertrainOwners.erase(id);RefreshPowertrainParticipants();
    RemoveDeformable(id);m_deformableOwners.erase(id);m_characters.erase(id);m_animationInstances.erase(id);m_physicalAnimations.erase(id);CancelPhysicalBalance(id);m_balances.erase(id);m_spriteAnimationOwners.erase(id);m_spriteSteps.erase(id);m_animationOwners.erase(id);m_jointOwners.erase(id);m_jointParticipants.erase(id);
    m_basicWaterOwners.erase(id);
    RemoveHair(id);
    m_navigationOwners.erase(id);
    m_scriptDefinitions.erase(id);m_scriptOwners.erase(id);m_characterOwners.erase(id);m_entityCategories.erase(id);m_hierarchy.DestroyObject(id);
    if(auto it=m_regionAssets.find(id);it!=m_regionAssets.end()){
        if(m_assets)for(auto& a:it->second){m_assets->ReleaseRef(a);auto ref=std::find(m_referencedAssets.begin(),m_referencedAssets.end(),a);if(ref!=m_referencedAssets.end())m_referencedAssets.erase(ref);}
        m_regionAssets.erase(it);
    }
    m_regionPending.erase(id);++m_entityVersion;
}
void RuntimeWorld::RebuildRegionGravity(const std::map<EntityId,std::string>& order) {
    m_gravityMap.Clear();m_gravityFields.clear();m_gravityVolumes.clear();m_gravityRegions.clear();
    std::vector<SceneObject> objects;for(const auto& [id,d]:m_scriptDefinitions)if(d.gravity&&RuntimeDefinition(id))objects.push_back(d);std::stable_sort(objects.begin(),objects.end(),[&](const auto& a,const auto& b){
        auto key=[&](EntityId id){auto it=order.find(id);return it==order.end()?std::string("0:")+std::to_string(id):it->second;};return key(a.id)<key(b.id);
    });
    for(auto& o:objects)if(o.gravity){auto g=*o.gravity;std::unique_ptr<GravityField> field;
        const auto rotation=glm::normalize(o.transform.rotation);
        if(g.kind==SceneGravityKind::Radial)field=std::make_unique<RadicalGravity>(o.transform.position,g.magnitude);
        else field=std::make_unique<UniformGravity>(rotation*glm::vec3(0,-g.magnitude,0));
        std::unique_ptr<GravityVolume> volume;
        if(g.regionShape==SceneRegionShape::Sphere)volume=std::make_unique<SphericalVolume>(o.transform.position,g.regionRadius);
        else volume=std::make_unique<OrientedGravityVolume>(o.transform.position,rotation,g.regionHalfExtents);
        m_gravityMap.AddRegion(*field,*volume);m_gravityFields.push_back(std::move(field));m_gravityVolumes.push_back(std::move(volume));m_gravityRegions.push_back({o.id,g,o.transform.position,rotation});
    }
}
