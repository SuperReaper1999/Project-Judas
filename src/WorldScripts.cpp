#include "PlanarAuthoring.h"
#include "planet/PlanetGeography.h"
#include "CollisionAuthoring.h"
#include "SceneSession.h"
#include "RuntimeWorld.h"
#include "planet/PlanetResidency.h"
#include "ResourceManager.h"
#include "InputSystem.h"
#include "PerformanceProfiler.h"
#include <algorithm>
#include <cmath>
#include <limits>

const SceneObject* RuntimeWorld::RuntimeDefinition(EntityId id) const {
    if(!IsPublished(id))return nullptr;
    if(const auto* e=FindEntity(id))if(e->lifecycle==EntityLifecycle::Destroyed)return nullptr;
    auto it=m_scriptDefinitions.find(id);return it==m_scriptDefinitions.end()?nullptr:&it->second;
}
BodyHandle RuntimeWorld::RuntimeBody(EntityId id) const {
    if(!RuntimeDefinition(id))return {};
    if(auto it=m_characters.find(id);it!=m_characters.end())return it->second.motor.observationBody;
    if(const auto* e=FindEntity(id))if(e->slot!=std::numeric_limits<size_t>::max())return m_dynamicBodies[e->slot].Handle();
    auto it=m_entityCategories.find(id);return it==m_entityCategories.end()?BodyHandle{}:it->second.body;
}
std::vector<SceneObject> RuntimeWorld::ScriptObjects(bool scriptedOnly) const {
    std::vector<SceneObject> result;
    if(scriptedOnly){result.reserve(m_scriptOwners.size());for(auto id:m_scriptOwners)if(RuntimeDefinition(id)){result.push_back(m_scriptDefinitions.at(id));++m_metadataWork.definitionsCopied;}}
    else {result.reserve(m_scriptDefinitions.size());for(const auto& [id,definition]:m_scriptDefinitions)if(RuntimeDefinition(id)){result.push_back(definition);++m_metadataWork.definitionsCopied;}}
    return result;
}
// Match ScriptObjects order without copying every scene definition.
// Wheel chassis references and descendant links are not parent links.
std::vector<EntityId> RuntimeWorld::ScriptChildren(EntityId parent) const {
    std::vector<EntityId> children;
    for (const auto &[id, definition] : m_scriptDefinitions)
        if (definition.parent == parent && RuntimeDefinition(id))
            children.push_back(id);
    return children;
}
std::vector<SceneObject> RuntimeWorld::ScriptSlots() const {
    std::vector<SceneObject> result;result.reserve(m_scriptOwners.size());
    for(auto id:m_scriptOwners)if(const auto* d=RuntimeDefinition(id)){
        SceneObject slots;slots.id=id;slots.scripts=d->scripts;
        m_metadataWork.scriptSlotsCopied+=slots.scripts.size();result.push_back(std::move(slots));
    }
    return result;
}
std::vector<std::pair<EntityId,uint64_t>> RuntimeWorld::ScriptKeys() const {
    std::vector<std::pair<EntityId,uint64_t>> keys;
    for(auto id:m_scriptOwners)if(const auto* d=RuntimeDefinition(id))
        for(const auto& slot:d->scripts)keys.emplace_back(id,slot.id);
    return keys;
}
std::vector<EntityId> RuntimeWorld::DefinitionIds() const {
    std::vector<EntityId> ids;ids.reserve(m_scriptDefinitions.size());
    for(const auto& [id,_]:m_scriptDefinitions)if(RuntimeDefinition(id))ids.push_back(id);
    return ids;
}
bool RuntimeWorld::SetRuntimeTransform(EntityId id,const SceneTransform& t){
    return SetRuntimePlacement(id,t,false);
}
bool RuntimeWorld::SetRuntimePlacement(EntityId id,const SceneTransform& t,bool includePrivate){
    if(auto def=m_scriptDefinitions.find(id);def!=m_scriptDefinitions.end())
        if((def->second.landscape&&def->second.landscape->planet)||PlanetGeography::Find(m_planets,id)){
            // Private restoration is not permission to detach geographic
            // support from its reserved planet footprint. Origin transactions
            // translate both owners directly; valid restores retain this pose.
            const auto& old=def->second.transform;
            const auto rotation=std::min(glm::length(old.rotation-t.rotation),glm::length(old.rotation+t.rotation));
            if(glm::distance(old.position,t.position)>.0001f||rotation>1e-6f||t.scale!=glm::vec3(1))return false;
        }

    const auto* authored=RuntimeDefinition(id);
    if(!authored&&includePrivate&&m_regionPending.count(id)){auto it=m_scriptDefinitions.find(id);if(it!=m_scriptDefinitions.end())authored=&it->second;}
    if(!authored)return false;
    if(m_runtimeTerrain && m_runtimeTerrain->Status(id) && t.scale!=glm::vec3(1))return false;
    if(!PlanarCommandAllowed(m_physics,RuntimeBody(id),{t.position,t.rotation}))return false;
    SceneObject placement;placement.body=authored->body;placement.transform=t;std::string placementError;if(!ValidateCollisionPlacement(placement,placementError))return false;
    // Baked static capacity data cannot silently follow a runtime teleport.
    if((authored->fluidVolume)&&(t.position!=authored->transform.position||t.rotation!=authored->transform.rotation||t.scale!=authored->transform.scale))return false;
    if((authored->deformable)&&t.scale!=glm::vec3(1))return false;
    if(!std::isfinite(glm::dot(t.position,t.position))||!std::isfinite(glm::dot(t.scale,t.scale))||
       !std::isfinite(glm::dot(t.rotation,t.rotation))||glm::dot(t.rotation,t.rotation)<1e-12f)return false;
    // Optional weather resolves owner placement before publication. Reject an
    // invalid region/frame here, inside the caller's error boundary, rather than
    // allowing a later fixed-step reconstruction to throw.
    if(authored->weather){
        if(glm::any(glm::lessThanEqual(glm::abs(t.scale),glm::vec3(1e-6f))))return false;
        auto candidate=*authored;candidate.transform=t;
        if(!ValidateWeatherSettings(ResolveWeatherSettings(candidate,m_settings.worldOrigin),placementError))return false;
    }
    if(auto it=m_characters.find(id);it!=m_characters.end()){
        it->second.motor.Reset(t.position,t.rotation);it->second.previous=t;
    }
    auto transform=t;transform.rotation=glm::normalize(t.rotation);
    auto& definition=m_scriptDefinitions.at(id);definition.transform=transform;
    // Explicit transform writes are teleports, not continuous kinematic motion.
    auto body=RuntimeBody(id);if(!body.IsValid()&&includePrivate&&m_regionPending.count(id)){auto it=m_entityCategories.find(id);if(it!=m_entityCategories.end())body=it->second.body;}if(body.IsValid()){
        auto position=transform.position;
        if(auto motor=m_characters.find(id);motor!=m_characters.end())position+=transform.rotation*motor->second.motor.settings.offset;
        m_physics.ResetBody(body,position,transform.rotation);
    }
    if(auto* e=FindEntity(id)){e->state.position=transform.position;e->state.rotation=transform.rotation;
        if(e->slot!=std::numeric_limits<size_t>::max()){m_dynamicBodies[e->slot].SetPoseFromState(transform.position,transform.rotation);m_dynamicBodies[e->slot].SnapPresentation();m_dynamicVisuals[e->slot].scale=transform.scale;}}
    if(auto* o=m_hierarchy.Find(id)){
        auto local=transform;if(o->parent){const auto* p=RuntimeDefinition(o->parent);if(p){auto parent=PresentedTransform(p->id,p->transform,1);
            local.position=glm::inverse(parent.rotation)*(transform.position-parent.position)/parent.scale;
            local.rotation=glm::inverse(parent.rotation)*transform.rotation;local.scale=transform.scale/parent.scale;}}
        o->transform=local;
    }
    for(auto& r:m_staticRenderables)if(r.id==id){
        r.position=transform.position;r.rotation=transform.rotation;r.scale=transform.scale;
        ExcludeFromStaticVisibility(r);
    }
    for(auto& e:m_audioEmitters)if(e.id==id)e.transform=transform;
    for(auto& e:m_particleEmitters)if(e.id==id)e.transform=transform;
    for(auto& c:m_renderCameras)if(c.id==id)c.transform=transform;
    if(m_runtimeTerrain && m_runtimeTerrain->IsLandscape(id))m_runtimeTerrain->Synchronize();
    return true;
}
bool RuntimeWorld::SetRuntimeMotionType(EntityId id,SceneBodyMotion motion,bool preserveVelocity,std::string& error){
    return ChangeMotion(id,motion,preserveVelocity,error,nullptr);
}

bool RuntimeWorld::MakeDynamic(const std::vector<EntityId>& ids,std::string& error){
    std::vector<EntityId> promoted;
    promoted.reserve(ids.size());
    // No script callback can observe the temporarily retained static records.
    // Finish even on a rejected body so earlier successes remain consistent.
    bool ok=true;
    try {
        for(auto id:ids){
            if(!ChangeMotion(id,SceneBodyMotion::Dynamic,false,error,&promoted)){
                ok=false;
                break;
            }
        }
    } catch (...) {
        CompactPromotions(promoted);
        throw;
    }
    CompactPromotions(promoted);
    return ok;
}

void RuntimeWorld::CompactPromotions(std::vector<EntityId>& promoted){
    if(promoted.empty())return;
    std::sort(promoted.begin(),promoted.end());
    const auto remove=[&](auto& records){
        records.erase(std::remove_if(records.begin(),records.end(),[&](const auto& record){
            return std::binary_search(promoted.begin(),promoted.end(),record.id);
        }),records.end());
    };
    remove(m_staticBodies);
    remove(m_staticRenderables);
    remove(m_extraEntities);
    for(size_t i=0;i<m_extraEntities.size();++i)
        m_entityIndex.at(m_extraEntities[i].id).second=i;
    m_entityIndexExtraSize=m_extraEntities.size();
}

bool RuntimeWorld::ChangeMotion(EntityId id,SceneBodyMotion motion,bool preserveVelocity,
                                std::string& error,std::vector<EntityId>* promoted){
    const auto* definition=RuntimeDefinition(id);auto* record=FindEntity(id);auto body=RuntimeBody(id);
    if(!definition||!definition->body||!body.IsValid()){
        error="authority change requires a live ordinary rigid body";return false;
    }
    if(motion!=SceneBodyMotion::Static&&motion!=SceneBodyMotion::Dynamic&&motion!=SceneBodyMotion::Kinematic){error="invalid body motion type";return false;}
    if(PlanetGeography::Find(m_planets,id)){
        error="A planet construction owns its static collision.";return false;
    }
    if(m_runtimeTerrain && m_runtimeTerrain->Status(id)){
        error="live terrain owns static collision chunks; body authority changes are unsupported";return false;
    }
    if((record&&record->fidelity!=SimulationFidelity::Full)||definition->body->managed||definition->characterMotor||definition->animation||definition->ragdoll||
       definition->combustible||definition->celestial||definition->gravity||
       definition->atmosphere||definition->fluidVolume||definition->deformable||
       definition->navigationSurface||m_jointParticipants.count(id)){
        error="this body's component ownership or fidelity does not support authority changes";return false;
    }
    const auto native=motion==SceneBodyMotion::Static?BodyMotionType::Static:motion==SceneBodyMotion::Dynamic?BodyMotionType::Dynamic:BodyMotionType::Kinematic;
    const auto previous=m_physics.GetMotionType(body);
    if(!m_physics.SetMotionType(body,native,definition->body->mass,preserveVelocity)){
        error="unsupported shape, mass or body authority transition";return false;
    }
    if(!record){
        // Native consumers may change an otherwise ordinary static actor in a
        // scene with no scripts. Give it normal identity bookkeeping lazily.
        EntityRecord retained;retained.id=id;retained.name=definition->name;retained.definition=*definition;
        retained.state.position=definition->transform.position;retained.state.rotation=definition->transform.rotation;
        retained.slot=std::numeric_limits<size_t>::max();retained.requiresFull=true;
        m_extraEntities.push_back(std::move(retained));record=FindEntity(id);
    }
    // A static actor acquires the existing moving presentation slot, preserving
    // its physical handle, tags and touch subscriptions. Slot ownership then
    // remains stable even when the body is made static again.
    if(record->slot==std::numeric_limits<size_t>::max()&&native!=BodyMotionType::Static){
        auto retained=*record;const auto pose=m_physics.GetTransform(body);const auto& settings=*definition->body;
        DynamicBody::Visual visual;visual.shape=settings.shape==SceneShape::Sphere?DynamicBody::Shape::Sphere:DynamicBody::Shape::Box;
        visual.halfExtents=settings.halfExtents;visual.radius=settings.radius;if(definition->render)visual.color=definition->render->color;
        DynamicVisual dv;dv.id=id;dv.name=definition->name;dv.hasRender=bool(definition->render);if(definition->render)dv.render=*definition->render;
        dv.compoundBoxes=settings.compoundBoxes;dv.scale=definition->transform.scale;dv.initialLinearVelocity=settings.initialLinearVelocity;
        retained.slot=m_dynamicBodies.size();retained.requiresFull=true;
        m_dynamicBodies.emplace_back(body,visual,pose.position,pose.rotation);m_dynamicVisuals.push_back(std::move(dv));
        auto& location=m_entityIndex.at(id);
        // Redirect identity immediately. During a batch all remaining extra
        // indices stay valid until the single stable compaction at the end.
        m_entities.push_back(std::move(retained));
        if(promoted){
            promoted->push_back(id);
        }else{
            const auto removed=location.second;
            m_extraEntities.erase(m_extraEntities.begin()+removed);
            for(size_t i=removed;i<m_extraEntities.size();++i)
                m_entityIndex.at(m_extraEntities[i].id).second=i;
            m_staticBodies.erase(std::remove_if(m_staticBodies.begin(),m_staticBodies.end(),[id](const auto& b){return b.id==id;}),m_staticBodies.end());
            m_staticRenderables.erase(std::remove_if(m_staticRenderables.begin(),m_staticRenderables.end(),[id](const auto& r){return r.id==id;}),m_staticRenderables.end());
        }
        location={false,m_entities.size()-1};
        m_entityIndexMainSize=m_entities.size();
        m_entityIndexExtraSize=m_extraEntities.size();
        m_entityCategories.at(id).staticPose = false;
        record=FindEntity(id);
    }
    m_scriptDefinitions.at(id).body->motion=motion;
    // Baseline authored definitions remain the Stop/reset source. Authority
    // changes pin their ordinary slot to Full so reconstruction cannot reapply
    // baseline authority while a command is active.
    record->requiresFull=true;
    if(previous!=native&&record->slot!=std::numeric_limits<size_t>::max()){
        auto& presentation=m_dynamicBodies[record->slot];presentation.SyncFromPhysics(m_physics);presentation.SnapPresentation();
    }
    ++m_entityVersion;return true;
}
void RuntimeWorld::StartScripts(const InputSystem* input){
    if(!m_scripts){if(!m_hasScripts)return;m_scripts=std::make_unique<ScriptSystem>(this,m_assets?m_assets->Assets():nullptr);}
    for(auto id:m_characterOwners)RuntimeCharacter(id);
    m_scripts->SynchronizeRuntime();m_scripts->Start(input);
}
void RuntimeWorld::UpdateScripts(const InputSystem* input,float dt){
    if(!m_scripts){if(!m_hasScripts)return;
        m_scripts=std::make_unique<ScriptSystem>(this,m_assets?m_assets->Assets():nullptr);}
    // Frame/start callbacks may query other motors before any fixed update.
    // Registration publishes geometry; it does not advance their simulation.
    for(auto id:m_characterOwners)RuntimeCharacter(id);
    m_scripts->SynchronizeRuntime();m_scripts->Frame(input,dt);
}
void RuntimeWorld::FixedScripts(const InputSystem* input,float dt){
    // Register authored motor geometry before this step, including its first one.
    for(auto id:m_characterOwners)RuntimeCharacter(id);
    SynchronizeJoints();
    if(!m_scripts){if(!m_hasScripts)return;
        m_scripts=std::make_unique<ScriptSystem>(this,m_assets?m_assets->Assets():nullptr);}
    if(m_scripts){m_scripts->SynchronizeRuntime();m_scripts->Fixed(input,dt);}
}

bool RuntimeWorld::RestoreScriptState(const std::vector<ScriptStateRecord>& records,std::string& error,bool resume){
    if(records.empty())return true;
    if(!m_scripts)m_scripts=std::make_unique<ScriptSystem>(this,m_assets?m_assets->Assets():nullptr);
    return m_scripts->Restore(records,error,resume);
}

void RuntimeWorld::UpdateUIScripts(InputSystem* input,float dt){
    if(!m_scripts){if(!m_hasScripts)return;m_scripts=std::make_unique<ScriptSystem>(this,m_assets?m_assets->Assets():nullptr);}
    for(auto id:m_characterOwners)RuntimeCharacter(id);
    bool wasPaused=m_ui&&m_ui->Paused();m_scripts->SynchronizeRuntime();m_scripts->UIFrame(input,dt);
    if(input&&!wasPaused&&m_ui&&m_ui->Paused())input->ConsumeBindings({"pause"});
}
void RuntimeWorld::DispatchUIEvents(const InputSystem* input,float dt){if(m_scripts)m_scripts->UIEvents(input,dt);}

void RuntimeWorld::DispatchPhysicsEvents(const InputSystem* input,float dt){
    if(!m_scripts)return; // No script consumers: do not scan/copy entity definitions.
    // Contact count may be large even when neither body owns a script. Profile
    // the dispatch batch once; callback asset scopes retain script attribution.
    JUDAS_PROFILE_SCOPE("JudasJS contact events");
    // Freeze pair->entity identities before any callback can destroy/spawn bodies.
    // Only bodies in actual observations need identity resolution. Exit events
    // can use the preceding generation's frozen identity after body destruction.
    auto resolve=[&](BodyHandle h){auto found=m_touchEntityHistory.find(h.id);
        if(found!=m_touchEntityHistory.end())return found->second;
        ++m_metadataWork.touchBodyResolutions;return EntityIdOfBody(h);};
    struct Delivery {EntityId a,b;PhysicsWorld::TouchEvent event;std::pair<EntityId,std::string> aa,bb;};
    std::vector<Delivery> deliveries;
    std::map<unsigned,EntityId> next;
    std::map<unsigned,std::pair<EntityId,std::string>> nextArticulation;
    // Many bones can touch the same floor. Remember the last non-bone only
    // while collecting this immutable batch. Never retain a miss across a
    // callback, a later tick or a body replacement.
    EntityId lastNonBone = 0;
    auto articulation = [&](BodyHandle h, EntityId entity) -> std::pair<EntityId, std::string> {
        const auto found = m_touchArticulationHistory.find(h.id);
        if (found != m_touchArticulationHistory.end()) return found->second;
        if (entity == lastNonBone || m_ragdolls.empty()) return {};
        auto identity = ArticulatedIdentity(entity);
        if (!identity.first) lastNonBone = entity;
        return identity;
    };
    for(const auto& event:m_physics.LastStepTouchEvents()){
        auto a=resolve(event.a),b=resolve(event.b);
        if(!a||!b)continue;
        auto aa=articulation(event.a,a),bb=articulation(event.b,b);deliveries.push_back({a,b,event,aa,bb});
        if(event.phase!=PhysicsWorld::TouchPhase::Exit){if(aa.first)nextArticulation[event.a.id]=aa;if(bb.first)nextArticulation[event.b.id]=bb;}
        if(event.phase!=PhysicsWorld::TouchPhase::Exit){next[event.a.id]=a;next[event.b.id]=b;}
    }
    if(m_scripts){m_scripts->SynchronizeRuntime();
        for(const auto& d:deliveries){m_scripts->PhysicsEvent(d.a,d.b,d.event,false,d.a,d.aa.second,d.bb.first,d.bb.second);m_scripts->PhysicsEvent(d.b,d.a,d.event,true,d.b,d.bb.second,d.aa.first,d.aa.second);
            // Forward the existing per-body-pair observation only on explicit
            // owner subscription. Internal self contacts do not call the same
            // owner twice or flood it with articulation constraint contacts;
            // scripts placed on individual bodies retain ordinary M42 delivery.
            auto subscribed=[&](EntityId owner){const auto* definition=RuntimeDefinition(owner);
                return definition&&definition->ragdoll&&definition->ragdoll->receiveContactEvents;};
            if(d.aa.first!=d.bb.first){
                if(d.aa.first&&d.aa.first!=d.a&&subscribed(d.aa.first))m_scripts->PhysicsEvent(d.aa.first,d.b,d.event,false,d.a,d.aa.second,d.bb.first,d.bb.second);
                if(d.bb.first&&d.bb.first!=d.b&&subscribed(d.bb.first))m_scripts->PhysicsEvent(d.bb.first,d.a,d.event,true,d.b,d.bb.second,d.aa.first,d.aa.second);
            }
        }}
    m_touchEntityHistory=std::move(next);m_touchArticulationHistory=std::move(nextArticulation);(void)input;(void)dt;
}
bool RuntimeWorld::SetColliderEnabled(EntityId id,bool enabled){
    if(const auto* d=RuntimeDefinition(id);d&&d->characterMotor){auto settings=*d->characterMotor;settings.enabled=enabled;SetCharacterSettings(id,settings);return true;}
    auto h=RuntimeBody(id);
    if(!h.IsValid())return false;
    auto& d=m_scriptDefinitions.at(id);
    if(!m_physics.SetBodyEnabled(h,PlanetResidency::CollisionEnabled(m_planets,d,enabled)))return false;
    if(d.body)d.body->enabled=enabled;
    if(m_runtimeTerrain)m_runtimeTerrain->Synchronize();
    return true;
}

bool RuntimeWorld::SetRuntimeCollisionFilter(EntityId id,unsigned layer,CategoryMask mask){
    const auto* definition=RuntimeDefinition(id);
    if(!definition||!definition->body||definition->characterMotor||definition->planet||
       !m_categories.collision.names.count(layer))return false;
    const auto handle=RuntimeBody(id);
    if(!handle.IsValid()||!m_physics.SetCollisionFilter(handle,layer,mask))return false;
    auto& settings=*m_scriptDefinitions.at(id).body;
    settings.collisionLayer=layer;
    settings.collisionMask=mask;
    if(m_runtimeTerrain)m_runtimeTerrain->Synchronize();
    if(auto* entity=FindEntity(id);entity&&entity->definition.body){
        entity->definition.body->collisionLayer=layer;
        entity->definition.body->collisionMask=mask;
    }
    return true;
}

void RuntimeWorld::SynchronizeJoints(){
    for(auto owner:m_jointOwners){const auto* definition=RuntimeDefinition(owner);
        auto it=m_runtimeJoints.find(owner);JointState state;
        if(!definition||!definition->joint){if(it!=m_runtimeJoints.end()){m_physics.DestroyJoint(it->second);m_runtimeJoints.erase(it);}continue;}
        const auto& j=*definition->joint;auto a=RuntimeBody(j.bodyA),b=RuntimeBody(j.bodyB);
        if(it!=m_runtimeJoints.end()&&m_physics.GetJoint(it->second,state)&&state.settings.bodyA.id==a.id&&state.settings.bodyB.id==b.id)continue;
        if(it!=m_runtimeJoints.end()){m_physics.DestroyJoint(it->second);m_runtimeJoints.erase(it);}
        if(!a.IsValid()||(j.bodyB&&!b.IsValid()))continue;
        auto settings=j.settings;settings.bodyA=a;settings.bodyB=b;
        if(!j.bodyB){settings.anchorB=definition->transform.position+definition->transform.rotation*settings.anchorB;settings.frameB=definition->transform.rotation*settings.frameB;}
        auto handle=m_physics.CreateJoint(settings);if(handle.IsValid())m_runtimeJoints[owner]=handle;
    }
}
JointHandle RuntimeWorld::RuntimeJoint(EntityId owner){SynchronizeJoints();auto it=m_runtimeJoints.find(owner);return it==m_runtimeJoints.end()?JointHandle{}:it->second;}

void RuntimeWorld::PresentationScripts(const InputSystem* input,float dt,float alpha){
    // Downstream of fixed simulation; reuse the renderer's existing pose history.
    if(m_scripts)m_scripts->Presentation(input,dt,alpha);
}

LocalizationSession& RuntimeWorld::Localization(){if(auto scenes=SceneControl())return scenes->Localization(m_assets);if(!m_localization)m_localization=std::make_unique<LocalizationSession>();m_localization->Bind(m_assets);return *m_localization;}

bool RuntimeWorld::SetRuntimeJoint(EntityId owner,const SceneJointComponent& authored,bool remove,std::string& error){
    const auto* def=RuntimeDefinition(owner);
    if(!def){error="stale joint owner";return false;}
    const auto prior=def->joint;
    auto old=m_runtimeJoints.find(owner);
    std::optional<SceneJointComponent> next;
    if(remove){
        if(old!=m_runtimeJoints.end()){
            m_physics.DestroyJoint(old->second);
            m_runtimeJoints.erase(old);
        }
        m_jointOwners.erase(owner);
    }else{
        // The stored definition always uses entity IDs and local frames. Resolve
        // physics handles and the owner's world-side pose in a separate value.
        auto s=authored.settings;
        s.bodyA=RuntimeBody(authored.bodyA);
        s.bodyB=RuntimeBody(authored.bodyB);
        const auto* a=RuntimeDefinition(authored.bodyA);
        const auto* b=RuntimeDefinition(authored.bodyB);
        if(!a||!a->body||(authored.bodyB&&(!b||!b->body))||!ValidJointSettings(s)||
           !s.bodyA.IsValid()||(authored.bodyB&&!s.bodyB.IsValid())||authored.bodyA==authored.bodyB||
           (!m_physics.IsDynamicBody(s.bodyA)&&(!authored.bodyB||!m_physics.IsDynamicBody(s.bodyB)))){
            error="joint requires valid body references/settings and a dynamic participant";return false;
        }
        if(!authored.bodyB){
            s.anchorB=def->transform.position+def->transform.rotation*s.anchorB;
            s.frameB=glm::normalize(def->transform.rotation*s.frameB);
        }
        // Validate and allocate before replacing any prior relationship.
        JointHandle replacement;
        JointState previous;
        if(old!=m_runtimeJoints.end()&&m_physics.GetJoint(old->second,previous)&&
           previous.settings.bodyA.id==s.bodyA.id&&previous.settings.bodyB.id==s.bodyB.id){
            replacement=old->second;
            if(!m_physics.SetJoint(replacement,s)){error="invalid joint configuration";return false;}
        }else{
            replacement=m_physics.CreateJoint(s);
            if(!replacement.IsValid()){error="joint allocation failed";return false;}
            if(old!=m_runtimeJoints.end())m_physics.DestroyJoint(old->second);
        }
        next=authored;
        next->settings.bodyA={};next->settings.bodyB={};
        m_runtimeJoints[owner]=replacement;
        m_jointOwners.insert(owner);
        m_jointParticipants.insert(next->bodyA);
        if(next->bodyB)m_jointParticipants.insert(next->bodyB);
    }
    m_scriptDefinitions.at(owner).joint=next;
    if(auto* e=FindEntity(owner))e->definition.joint=next;
    if(auto* h=m_hierarchy.Find(owner))h->joint=next;

    // Only removed endpoints need a membership check. Other owners, including
    // disabled joints, still require a live body for later reconfiguration.
    if(prior)for(auto id:{prior->bodyA,prior->bodyB}){
        if(!id||(next&&(next->bodyA==id||next->bodyB==id)))continue;
        const bool retained=std::any_of(m_jointOwners.begin(),m_jointOwners.end(),[&](EntityId other){
            const auto it=m_scriptDefinitions.find(other);
            if(it==m_scriptDefinitions.end()||!it->second.joint)return false;
            const auto& joint=*it->second.joint;
            return joint.bodyA==id||joint.bodyB==id;
        });
        if(!retained)m_jointParticipants.erase(id);
    }
    return true;
}

ScriptSystem& RuntimeWorld::PrepareScriptTools(){
    if(!m_scripts)m_scripts=std::make_unique<ScriptSystem>(this,m_assets?m_assets->Assets():nullptr);
    return *m_scripts;
}
