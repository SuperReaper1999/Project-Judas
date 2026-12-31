#include "Prefab.h"
#include "CollisionAsset.h"
#include "NetworkSession.h"
#include "PlanetTiles.h"
#include "WorldPersistence.h"
#include "fluid/GameWaterRuntime.h"
#include "SceneFingerprint.h"
#include "PowertrainAuthoring.h"
#include "RuntimeWorld.h"
#include "planet/PlanetResidency.h"
#include "ResourceManager.h"
#include "SceneSerialization.h"
#include "PerformanceProfiler.h"
#include "terrain/TerrainPersistence.h"
#include <algorithm>
#include <limits>
#include <sstream>

namespace {
bool ReliableParticleParticipant(const RuntimeWorld& world) {
    for(const auto& object:world.ScriptObjects())
        if(object.particleEmitter && object.particleEmitter->impacts==ParticleImpactDelivery::Reliable &&
           !world.IsTransientEntity(object.id)) return true;
    return false;
}
// Keep dead render-target identities referenced by surviving consumers.
std::set<EntityId> RetiredCameraReferences(const RuntimeWorld& world,
                                          const std::function<bool(EntityId)>& includes) {
    std::set<EntityId> result;
    if(!std::any_of(world.PresentationCameras().begin(),world.PresentationCameras().end(),
                   [&](const auto& camera){const auto* owner=world.FindEntity(camera.id);
                       return owner&&owner->lifecycle==EntityLifecycle::Destroyed;}))return result;
    for(const auto& object:world.ScriptObjects()) {
        if(!includes(object.id))continue;
        if(!object.render||!object.render->textureCamera)continue;
        const auto id=object.render->textureCamera;
        const auto* record=world.FindEntity(id);
        if(record&&record->lifecycle==EntityLifecycle::Destroyed&&
           std::any_of(world.PresentationCameras().begin(),world.PresentationCameras().end(),
                       [id](const auto& camera){return camera.id==id;}))result.insert(id);
    }
    return result;
}
void transform(SaveArchive& a,SceneTransform& t){a(t.position,t.rotation,t.scale);}
void physical(SaveArchive& a,EntityPhysicalState& s){a(s.position,s.rotation,s.linearVelocity,s.angularVelocity);}
void pose(SaveArchive& a,SkeletalPose& p){uint32_t n=uint32_t(p.local.size());a(n);a.Require(n<=kModelNodeLimit,"saved pose joint limit");if(a.reading)p.local.resize(n);for(auto& t:p.local)a(t.translation,t.rotation,t.scale);}
void playback(SaveArchive& a,AnimationPlayback& p){a(p.clip,p.playing,p.loop,p.stopped,p.speed,p.time);a.Require(p.time>=0,"negative saved animation time");}
void contribution(SaveArchive& a,PoseContribution& c,const Skeleton& s){pose(a,c.pose);pose(a,c.reference);a(c.weight,c.enabled,c.additive,c.order);std::vector<std::string> keys;if(!a.reading)for(int n:c.mask)keys.push_back(SkeletonJointKey(s,n));a(keys);if(a.reading){std::string e;a.Require(ResolveJointMask(s,keys,c.mask,e),"saved joint mask invalid");a.Require(ValidPose(s,c.pose,e),"saved contribution pose invalid");if(!c.reference.local.empty())a.Require(ValidPose(s,c.reference,e),"saved reference pose invalid");}a.Require(c.weight>=0&&c.weight<=1,"saved pose weight invalid");}
void layerSettings(SaveArchive& a,AnimationLayerSettings& s){a(s.id,s.clip,s.referenceClip,s.enabled,s.additive,s.weight,s.speed,s.time,s.referenceTime,s.mask);std::string error;a.Require(ValidAnimationLayers({s},error),"invalid saved animation layer");}
void constraint(SaveArchive& a,JointSettings& s,unsigned version){a(s.type,s.anchorA,s.anchorB,s.frameA,s.frameB,s.enabled,s.limits,s.motor,s.spring,s.lower,s.upper,s.speed,s.maxForce,s.rest,s.stiffness,s.damping);if(version>=2)a(s.rotationalResistance);a.Require(ValidJointSettings(s),"invalid saved constraint");}
std::string SpriteContent(RuntimeWorld& w,const std::function<bool(uint64_t)>& includes){
 std::map<std::string,std::string> sheets;
 for(const auto& o:w.ScriptObjects())if(includes(o.id)&&o.render&&o.render->spritePlayback){
  const auto& id=o.render->spritePlayback->sheet;if(sheets.count(id))continue;std::string error;
  auto sheet=w.Resources()?w.Resources()->GetSpriteSheet(id,error):nullptr;
  if(!sheet)throw std::runtime_error("required sprite sheet "+id+": "+error);
  sheets[id]=SceneFingerprintSha256(EncodeSpriteSheet(*sheet));
 }
 std::string content;for(const auto& [id,hash]:sheets)content+=id+":"+hash+"\n";
 return content;
}
bool NeedsAnimationObservation(const RuntimeWorld::AnimationInstance& instance){return instance.asset&&std::any_of(instance.asset->clips.begin(),instance.asset->clips.end(),[](const auto& clip){return !clip.events.empty()||!clip.motion.empty();});}
uint32_t count(SaveArchive& a,size_t size,uint32_t limit=8192){uint32_t n=uint32_t(size);a(n);a.Require(n<=limit,"participant record limit");return n;}

// A landscape seed is not the body that supported the actor. Each published
// collision page has an immutable digest over chunk (x,z), vertices and indices
// (TerrainGeometryPages.cpp). Resolve it under the saved owner and placement.
// Never page in a mesh, guess by proximity or use a solver slot as a save ID.
struct ContactOwners {
    RuntimeWorld &world;
    RuntimeTerrain *terrain;
    std::map<unsigned,uint64_t> indices;
    std::vector<BodyHandle> handles;
    std::set<uint64_t> used;

    ContactOwners(RuntimeWorld &w, RuntimeTerrain *t) : world(w), terrain(t) {}
    std::map<unsigned,std::string> keys;
    const std::string &Page(BodyHandle h) {
        auto [entry,first]=keys.try_emplace(h.id);
        if (!first) return entry->second;
        Shape shape;
        BodyTransform pose;
        if (!world.Physics().GetBodyShape(h,shape,pose,false) || !shape.asset ||
            !shape.asset->acquirePage || shape.asset->sourceFingerprint.size()!=64) return entry->second;
        SaveArchive key;
        auto mesh=shape.asset->sourceFingerprint, settings=shape.asset->settingsFingerprint;
        for(int i=0;i<3;++i) if(pose.position[i]==0) pose.position[i]=0;
        for(int i=0;i<4;++i) if(pose.rotation[i]==0) pose.rotation[i]=0;
        key(mesh,settings,pose.position,pose.rotation);
        entry->second=SceneFingerprintSha256(key.bytes);
        return entry->second;
    }
    uint64_t Identity(BodyHandle h) {
        if (!terrain) return world.EntityIdOfBody(h);
        auto [i,inserted]=indices.emplace(h.id,handles.size()+1);
        if (inserted) handles.push_back(h);
        return i->second;
    }
    BodyHandle Resolve(uint64_t ref) {
        if (!terrain) return world.RuntimeBody(ref);
        if (!ref || ref>handles.size()) return {};
        used.insert(ref);
        return handles[ref-1];
    }
    void Table(SaveArchive &a) {
        auto n=count(a,handles.size(),32768);
        a.Require(terrain && n,"missing terrain contact owners");
        std::map<EntityId,std::map<std::string,BodyHandle>> pages;
        std::set<unsigned> seen;
        for (uint32_t i=0;i<n;++i) {
            EntityId owner=0;
            std::string key;
            if (!a.reading) {
                auto h=handles[i];
                owner=terrain->OwnerOf(h);
                if (owner) {
                    key=Page(h);
                    a.Require(!key.empty(),"terrain contact has no durable geometry");
                } else {
                    owner=world.EntityIdOfBody(h);
                    a.Require(owner && world.RuntimeBody(owner).id==h.id,"ambiguous contact owner");
                }
            }
            a(owner,key);
            a.Require(owner && (key.empty() || key.size()==64),"invalid contact identity");
            if (!a.reading) continue;
            BodyHandle h;
            if (key.empty()) h=world.RuntimeBody(owner);
            else {
                auto [it,first]=pages.try_emplace(owner);
                if (first) for (auto b:terrain->Bodies(owner)) {
                    auto page=Page(b);
                    if (!page.empty()) a.Require(it->second.emplace(page,b).second,
                                                "ambiguous terrain contact geometry");
                }
                auto match=it->second.find(key);
                a.Require(match!=it->second.end(),"saved terrain contact geometry unavailable or changed");
                h=match->second;
            }
            a.Require(h.IsValid() && seen.insert(h.id).second,"contact body missing or duplicated");
            handles.push_back(h);
        }
    }
};

// ScriptObjects enumerates by entity ID, but Build creates bodies in scene
// order. Even with identical poses, changing the order of constraint pairs
// changes the next iterative solve. Permute only the durable body entries in
// the embedded scene. Other objects and the ID-keyed state records stay put.
void PreserveBodyOrder(RuntimeWorld& world, const std::vector<SceneObject>& objects, Scene& scene) {
    std::map<decltype(BodyHandle::id), size_t> source;
    std::vector<size_t> destinations;
    for (size_t i = 0; i < objects.size(); ++i) {
        if (!objects[i].body) continue;
        auto handle = world.RuntimeBody(objects[i].id);
        if (!handle.IsValid()) continue;
        if (!source.emplace(handle.id, i).second)
            throw std::runtime_error("duplicate saved body identity");
        destinations.push_back(i);
    }
    size_t next = 0;
    for (auto handle : world.Physics().AliveBodies()) {
        auto from = source.find(handle.id);
        if (from == source.end()) continue;
        const auto to = destinations.at(next++);
        if (to != from->second) scene.Objects()[to] = objects[from->second];
    }
    if (next != destinations.size()) throw std::runtime_error("missing saved body identity");
}

const char* UnsupportedSnapshotComponent(const SceneObject& object) {
 if(object.atmosphere)return "atmosphere";
 if(object.combustible)return "combustion";
 return nullptr;
}
}
bool WorldPersistence::IncludesEntity(const RuntimeWorld& world,uint64_t id) {
 if(!world.IsTransientEntity(id))return true;
 // Articulation children are transient engine objects but durable physical
 // participants of their saved owner. Other explicitly excluded actors are not.
 for(const auto& [_,rig]:world.m_ragdolls)
  for(const auto& bone:rig.bodies)if(bone.entity==id)return true;
 return false;
}
void WorldPersistence::Entities(RuntimeWorld& w,SaveArchive& a){EntitiesExtended(w,a,2);}
void WorldPersistence::EntitiesExtended(RuntimeWorld& w,SaveArchive& a,unsigned version){
 std::vector<SceneObject> objects;std::string text;uint64_t next=w.m_nextRuntimeId;double time=w.m_simulationTime;
 if(!a.reading){
  Scene scene;scene.Settings()=w.m_settings;
  // Capture is owner-thread only. Refresh on the first joint as RuntimeJoint
  // would, then reuse that mapping for this read-only participant traversal.
  bool jointsReady=false;
  for(auto o:w.ScriptObjects()){
   if(!IncludesEntity(w,o.id))continue;
   if(o.deformable){std::string error;auto* deform=w.RuntimeDeformable(o.id,error);if(!deform)throw std::runtime_error(error);*o.deformable=deform->settings;}
   auto t=w.PresentedTransform(o.id,o.transform,1);o.transform=t;o.tags=w.TagsOf(o.id);o.renderLayer=w.RenderLayerOf(o.id);
   auto body=w.RuntimeBody(o.id);
   if(o.body&&body.IsValid()){
    w.Physics().GetCollisionFilter(body,o.body->collisionLayer,o.body->collisionMask);
    // Save collider intent. A proxy can be inactive solely because of residency.
    if((!w.m_runtimeTerrain||!w.m_runtimeTerrain->IsLandscape(o.id)) && !PlanetResidency::StaticFeature(w.m_planets,o))
     o.body->enabled=w.Physics().IsBodyEnabled(body);
    o.body->sensor=w.Physics().IsBodySensor(body);
   }
   if(o.particleEmitter)for(auto& source:w.m_particleEmitters)if(source.id==o.id)*o.particleEmitter=source.pool.settings;
   if(o.renderCamera)for(auto& camera:w.m_renderCameras)if(camera.id==o.id)*o.renderCamera=camera.settings;
   if(o.audioEmitter)for(auto& source:w.m_audioEmitters)if(source.id==o.id)*o.audioEmitter=source.settings;
   if(o.joint){
    if(!jointsReady){w.SynchronizeJoints();jointsReady=true;}
    auto it=w.m_runtimeJoints.find(o.id);JointState state;
    if(it!=w.m_runtimeJoints.end()&&w.Physics().GetJoint(it->second,state)){
     o.joint->settings=state.settings;
     if(!o.joint->bodyB){auto inverse=glm::inverse(o.transform.rotation);o.joint->settings.anchorB=inverse*(state.settings.anchorB-o.transform.position);o.joint->settings.frameB=inverse*state.settings.frameB;}
     o.joint->settings.bodyA={};o.joint->settings.bodyB={};
    }
   }
   if(!scene.InsertObject(o))throw std::runtime_error("duplicate snapshot entity");
  }
  objects=scene.Objects();
  PreserveBodyOrder(w,objects,scene);
  for(auto id:RetiredCameraReferences(w,[&](auto id){return IncludesEntity(w,id);})) {
   SceneObject camera;camera.id=id;camera.name="Destroyed camera reference";
   camera.renderCamera=SceneRenderCameraComponent{};camera.renderCamera->enabled=false;
   if(!scene.InsertObject(camera))throw std::runtime_error("duplicate retired camera identity");
  }
  SaveSceneToString(scene,text);
 }
 a(text,next,time);
 for(const auto& o:w.ScriptObjects())if(o.id>=kRuntimeEntityIdBase)a.Require(next>o.id,"saved allocation counter aliases live identity");
 a.Require(next>=kRuntimeEntityIdBase&&next<=uint64_t(std::numeric_limits<int64_t>::max())&&time>=0,"invalid saved world counters");
 if(a.reading){w.m_nextRuntimeId=next;w.m_simulationTime=time;}
 auto n=count(a,objects.size());a.Require(!a.reading||n==w.ScriptObjects().size(),"incomplete saved entity records");std::set<EntityId> seen;
 for(uint32_t i=0;i<n;++i){EntityId id=0;EntityPhysicalState state;bool hasState=false,authored=true,transient=false;SimulationFidelity fidelity=SimulationFidelity::Full;CoarseMotion coarse=CoarseMotion::Settled;double dormant=-1;bool forced=false;SimulationFidelity forcedValue=SimulationFidelity::Full;
  if(!a.reading){id=objects.at(i).id;hasState=w.GetEntityState(id,state);
   // Full rigid bodies can be prescribed directly (including slotless static
   // articulation anchors). Reduced state and motor query proxies do not own it.
   if(auto* record=w.FindEntity(id);record&&record->fidelity==SimulationFidelity::Full&&objects.at(i).body&&!objects.at(i).characterMotor)
    if(auto body=w.RuntimeBody(id);body.IsValid()){
     const auto pose=w.Physics().GetTransform(body);state.position=pose.position;state.rotation=pose.rotation;
     state.linearVelocity=w.Physics().GetLinearVelocity(body);state.angularVelocity=w.Physics().GetAngularVelocity(body);hasState=true;
    }
   if(auto* e=w.FindEntity(id)){authored=e->authored;transient=e->transient;fidelity=e->fidelity;coarse=e->coarseMotion;dormant=e->dormantSinceSeconds;forced=e->forcedFidelity.has_value();if(forced)forcedValue=*e->forcedFidelity;}}
  a(id,hasState,authored,transient,fidelity,coarse,dormant,forced,forcedValue);physical(a,state);bool bodyPresent=!a.reading&&w.RuntimeBody(id).IsValid();a(bodyPresent);a.Require(seen.insert(id).second&&w.RuntimeDefinition(id),"unknown/duplicate saved entity");
  a.Require(int(fidelity)>=0&&int(fidelity)<=2&&int(coarse)>=0&&int(coarse)<=1,"invalid saved fidelity");
  if(a.reading&&hasState)a.Require(w.SetEntityState(id,state),"cannot restore physical state");
  if(bodyPresent){auto handle=w.RuntimeBody(id);a.Require(handle.IsValid(),"saved force body missing");if(a.reading&&hasState&&fidelity==SimulationFidelity::Full&&w.RuntimeDefinition(id)->body&&!w.RuntimeDefinition(id)->characterMotor){w.Physics().SetLinearVelocity(handle,state.linearVelocity);w.Physics().SetAngularVelocity(handle,state.angularVelocity);}w.Physics().PersistBodyForces(a,handle);if(version>=2)w.Physics().PersistBodyMass(a,handle);}
  if(a.reading){if(auto* e=w.FindEntity(id)){e->authored=authored;e->transient=transient;e->coarseMotion=coarse;e->dormantSinceSeconds=dormant;if(forced){a.Require(int(forcedValue)>=0&&int(forcedValue)<=2,"invalid saved forced fidelity");e->forcedFidelity=forcedValue;}if(fidelity!=SimulationFidelity::Full){std::string error;a.Require(w.SetEntityFidelity(id,fidelity,&error),"cannot restore entity fidelity");}}}
 }
 bool view=bool(w.view);a(view);if(view){RuntimeWorld::RuntimeView v;if(!a.reading)v=*w.view;transform(a,v.pose);a(v.fov);if(a.reading)a.Require(w.SetRuntimeView(v.pose,v.fov),"invalid saved view");}
}
void WorldPersistence::Motors(RuntimeWorld& w,SaveArchive& a){
 auto n=count(a,w.m_characters.size());a.Require(n==w.m_characters.size(),"incomplete motor records");std::set<EntityId> seen;
 for(uint32_t i=0;i<n;++i){EntityId id=0,support=0;std::vector<EntityId> ignored;CharacterMotor* motor=nullptr;
  if(!a.reading){auto it=w.m_characters.begin();std::advance(it,i);id=it->first;motor=&it->second.motor;support=w.EntityIdOfBody(motor->result.support);for(auto b:motor->filter.ignoredBodies){auto entity=w.EntityIdOfBody(b);a.Require(entity!=0,"motor has unowned ignored body");if(std::find(ignored.begin(),ignored.end(),entity)==ignored.end())ignored.push_back(entity);}}
  a(id,support,ignored);if(a.reading)motor=w.RuntimeCharacter(id);a.Require(motor&&seen.insert(id).second,"unknown/duplicate motor");motor->Persist(a);
  if(a.reading){
   // Reconstruct the derived query capsule before resumed scripts can query it;
   // this neither advances the motor nor substitutes proxy velocity for root motion.
   auto body=motor->observationBody;a.Require(body.IsValid(),"missing restored motor observation body");
   w.Physics().ResetBody(body,motor->position+motor->orientation*motor->settings.offset,motor->orientation);
   a.Require(w.Physics().SetBodyEnabled(body,motor->settings.enabled)&&w.Physics().SetCollisionFilter(body,motor->settings.collisionLayer,motor->settings.collisionMask)&&w.Physics().SetBodyTags(body,w.TagsOf(id)),"invalid restored motor observation settings");
   motor->result.support=support?w.CollisionBodyNear(support,motor->position):BodyHandle{};a.Require(!support||motor->result.support.IsValid(),"missing required support body");motor->filter.ignoredBodies.clear();for(auto e:ignored){auto bodies=w.OwnedCollisionBodies(e);a.Require(!bodies.empty(),"missing ignored body reference");motor->filter.ignoredBodies.insert(motor->filter.ignoredBodies.end(),bodies.begin(),bodies.end());}auto& p=w.m_characters.at(id).previous;p.position=motor->position;p.rotation=motor->orientation;}
 }
}
void WorldPersistence::Wheels(RuntimeWorld& w,SaveArchive& a){
 auto n=count(a,w.m_wheelOwners.size());a.Require(n==w.m_wheelOwners.size(),"incomplete wheel records");std::set<EntityId> seen;
 for(uint32_t i=0;i<n;++i){EntityId id=0;WheelInstance* wheel=nullptr;
  if(!a.reading){auto owner=w.m_wheelOwners.begin();std::advance(owner,i);id=*owner;wheel=w.RuntimeWheel(id);}
  a(id);if(a.reading)wheel=w.RuntimeWheel(id);a.Require(wheel&&seen.insert(id).second,"unknown/duplicate wheel");a.Require(w.RuntimeDefinition(wheel->settings.chassis)&&!w.IsTransientEntity(wheel->settings.chassis),"required wheel chassis missing/transient");wheel->Persist(a);
  if(a.reading){const auto chassis=w.RuntimeBody(w.WheelChassisEntity(wheel->settings));wheel->state.available=wheel->settings.enabled&&w.Physics().IsBodyEnabled(chassis)&&w.Physics().IsDynamicBody(chassis);wheel->Publish(w.Physics(),chassis);wheel->previous=wheel->state;}
 }
 if(a.reading)w.PublishWheels();
}
bool WorldPersistence::CaptureWheel(RuntimeWorld& w,EntityId id,std::string& bytes,std::string& error){
 try{auto* wheel=w.RuntimeWheel(id);if(!wheel){bytes.clear();return true;}SaveArchive a;wheel->Persist(a);a.Require(a.bytes.size()<=1024,"wheel snapshot bound");bytes=std::move(a.bytes);return true;}catch(const std::exception& e){error=e.what();return false;}
}
void WorldPersistence::Powertrains(RuntimeWorld& w,SaveArchive& a){
 auto n=count(a,w.m_powertrainOwners.size());a.Require(n==w.m_powertrainOwners.size(),"incomplete powertrain records");std::set<EntityId> seen;
 for(uint32_t i=0;i<n;++i){EntityId id=0;PowertrainInstance* train=nullptr;if(!a.reading){auto owner=w.m_powertrainOwners.begin();std::advance(owner,i);id=*owner;train=w.RuntimePowertrain(id);}a(id);if(a.reading)train=w.RuntimePowertrain(id);a.Require(train&&seen.insert(id).second,"unknown/duplicate powertrain");
  for(auto target:PowertrainReferences(train->settings))a.Require(w.RuntimeDefinition(target)&&!w.IsTransientEntity(target),"required powertrain terminal/bearing missing/transient");
  train->Persist(a);
 }
 if(a.reading)w.PublishPowertrains(0);
}
bool WorldPersistence::CapturePowertrain(RuntimeWorld& w,EntityId id,std::string& bytes,std::string& error){try{auto* train=w.RuntimePowertrain(id);if(!train){bytes.clear();return true;}SaveArchive a;train->Persist(a);a.Require(a.bytes.size()<=64*1024,"powertrain snapshot bound");bytes=std::move(a.bytes);return true;}catch(const std::exception& e){error=e.what();return false;}}
bool WorldPersistence::RestorePowertrain(RuntimeWorld& w,EntityId id,const std::string& bytes,std::string& error){const bool pending=w.m_regionPending.erase(id)!=0;try{auto* train=w.RuntimePowertrain(id);SaveArchive a(bytes);a.Require(train&&bytes.size()<=64*1024,"saved powertrain unavailable");train->Persist(a);a.Finish();if(pending)w.m_regionPending.insert(id);return true;}catch(const std::exception& e){if(pending)w.m_regionPending.insert(id);error=e.what();return false;}}
bool WorldPersistence::RestoreWheel(RuntimeWorld& w,EntityId id,const std::string& bytes,std::string& error){
 const bool pending=w.m_regionPending.erase(id)!=0;
 try{auto* wheel=w.RuntimeWheel(id);SaveArchive a(bytes);a.Require(wheel&&bytes.size()<=1024,"saved wheel unavailable");wheel->Persist(a);a.Finish();const auto chassis=w.RuntimeBody(w.WheelChassisEntity(wheel->settings));wheel->state.available=wheel->settings.enabled&&w.Physics().IsBodyEnabled(chassis)&&w.Physics().IsDynamicBody(chassis);wheel->Publish(w.Physics(),chassis);wheel->previous=wheel->state;if(pending)w.m_regionPending.insert(id);return true;}catch(const std::exception& e){if(pending)w.m_regionPending.insert(id);error=e.what();return false;}
}
// Identical instance payload for durable saves and bounded region suspension.
void WorldPersistence::InstanceAnimation(RuntimeWorld& w,EntityId id,SaveArchive& a){
 auto* instance=w.RuntimeAnimation(id);a.Require(instance&&instance->asset,"animation asset not ready");
 auto& v=*instance;const auto& skeleton=v.asset->skeleton;auto validClip=[&](const std::string& clip){return clip.empty()||std::any_of(v.asset->clips.begin(),v.asset->clips.end(),[&](const auto& c){return c.name==clip;});};
  playback(a,v.playback);a.Require(v.playback.clip.empty()||std::any_of(v.asset->clips.begin(),v.asset->clips.end(),[&](const auto& c){return c.name==v.playback.clip;}),"saved clip unavailable");a(v.mixer.elapsed,v.mixer.duration,v.mixer.paused);a.Require(v.mixer.elapsed>=0&&v.mixer.duration>=0,"invalid saved mixer time");auto sources=count(a,v.mixer.outgoing.size(),16);if(a.reading)v.mixer.outgoing.resize(sources);for(auto& source:v.mixer.outgoing){playback(a,source.playback);a.Require(validClip(source.playback.clip),"saved outgoing clip unavailable");a(source.weight);a.Require(source.weight>=0&&source.weight<=1,"invalid saved mixer weight");}
  auto layers=count(a,v.layers.size(),16);std::vector<RuntimeWorld::AnimationLayer> restored;
  for(uint32_t l=0;l<layers;++l){RuntimeWorld::AnimationLayer layer;if(!a.reading)layer=v.layers.at(l);layerSettings(a,layer.settings);playback(a,layer.playback);a.Require(validClip(layer.playback.clip)&&validClip(layer.settings.referenceClip),"saved layer clip unavailable");std::vector<std::string> mask;if(!a.reading)for(auto index:layer.mask)mask.push_back(SkeletonJointKey(skeleton,index));a(mask);if(a.reading){std::string e;a.Require(ResolveJointMask(skeleton,mask,layer.mask,e),"saved layer mask invalid");}pose(a,layer.reference);std::string e;a.Require(layer.reference.local.empty()||ValidPose(skeleton,layer.reference,e),"invalid saved layer reference pose");a.Require(std::none_of(restored.begin(),restored.end(),[&](const auto& v){return v.settings.id==layer.settings.id;}),"duplicate saved layer");restored.push_back(std::move(layer));}
  if(a.reading)v.layers=std::move(restored);
  pose(a,v.sourcePose);pose(a,v.finalPose);std::string error;a.Require(ValidPose(skeleton,v.sourcePose,error)&&ValidPose(skeleton,v.finalPose,error),"invalid saved skeletal pose");
  auto external=count(a,v.external.size(),16);std::map<std::string,PoseContribution> contributions;
  for(uint32_t j=0;j<external;++j){std::string key;PoseContribution c;if(!a.reading){auto it=v.external.begin();std::advance(it,j);key=it->first;c=it->second;}a(key);contribution(a,c,skeleton);a.Require(contributions.emplace(key,std::move(c)).second,"duplicate pose producer");}
  if(a.reading){v.external=std::move(contributions);v.skin=ResolveDrawSkin(*v.asset,v.finalPose);v.previousWorld.clear();v.recentWorld.clear();v.motionDt=0;v.step={};v.scriptAdvanced=false;v.previousFinalPose=v.finalPose;v.fullBodyIK.reset();v.preparedM70=false;
    // Durable target intent lives in the ordinary entity definition; recreate
    // only the mapping here, never an invented prior fixed sample or solve cache.
    const auto* definition=w.RuntimeDefinition(id);
    if(definition&&definition->animation&&definition->animation->fullBodyIK){
      FullBodyIKRuntime restoredIK;restoredIK.settings=*definition->animation->fullBodyIK;
      a.Require(PrepareFullBodyIK(skeleton,restoredIK.settings,restoredIK.mapping,error),"saved full-body IK mapping invalid: "+error);
      restoredIK.prepared=true;v.fullBodyIK=std::move(restoredIK);
    }}
}
void WorldPersistence::AnimationObservation(RuntimeWorld& w,EntityId id,SaveArchive& a){
 auto* instance=w.RuntimeAnimation(id);a.Require(instance&&instance->asset,"missing animation observation owner");auto& step=instance->step;
 a(step.motion.translation,step.motion.rotation,step.overflow);auto n=count(a,step.events.size(),256);if(a.reading)step.events.resize(n);
 for(auto& hit:step.events){a(hit.event.id,hit.event.name,hit.event.data,hit.event.time,hit.clip,hit.source,hit.crossing,hit.weight,hit.reverse);
  a.Require(hit.event.id.size()<=128&&hit.event.name.size()<=128&&hit.event.data.size()<=4096&&hit.source.size()<=256&&hit.weight>=0&&hit.weight<=1,"invalid saved animation event");
  auto clip=std::find_if(instance->asset->clips.begin(),instance->asset->clips.end(),[&](const auto& c){return c.name==hit.clip;});a.Require(clip!=instance->asset->clips.end(),"saved event clip missing");
  a.Require(std::any_of(clip->events.begin(),clip->events.end(),[&](const auto& e){return e.id==hit.event.id&&e.name==hit.event.name&&e.time==hit.event.time&&e.data==hit.event.data;}),"saved marker no longer matches authored track");
 }
 if(a.reading)instance->scriptAdvanced=false;
}
bool WorldPersistence::CanSuspendAnimation(RuntimeWorld& w,EntityId id){auto p=w.m_physicalAnimations.find(id);return !w.RagdollActive(id)&&!w.m_ragdollReturns.count(id)&&(p==w.m_physicalAnimations.end()||(!p->second.pending&&p->second.mode==PhysicalAnimationMode::Animation));}
bool WorldPersistence::CaptureAnimation(RuntimeWorld& w,EntityId id,std::string& bytes,std::string& error){try{SaveArchive a;InstanceAnimation(w,id,a);if(NeedsAnimationObservation(*w.RuntimeAnimation(id))){AnimationObservation(w,id,a);a.bytes="M95A"+a.bytes;}a.Require(a.bytes.size()<=1024*1024,"region animation snapshot exceeds 1 MiB");bytes=std::move(a.bytes);return true;}catch(const std::exception& e){error=e.what();return false;}}
bool WorldPersistence::CaptureKinematic(RuntimeWorld& w,EntityId id,std::string& bytes,std::string& error){
 try{auto body=w.RuntimeBody(id);if(!w.Physics().IsKinematicBody(body)){bytes.clear();return true;}SaveArchive a;w.Physics().PersistKinematic(a,body);a.Require(a.bytes.size()<=1024,"kinematic snapshot bound");bytes=std::move(a.bytes);return true;}catch(const std::exception& e){error=e.what();return false;}
}
bool WorldPersistence::RestoreKinematic(RuntimeWorld& w,EntityId id,const std::string& bytes,std::string& error,glm::dvec3 capturedOriginDelta){
 // Region restoration uses a private, disabled actor; only native fixup may
 // resolve its body before publication. No callback or integration occurs here.
 const bool pending=w.m_regionPending.erase(id)!=0;bool ok=false;
 try{SaveArchive a(bytes);a.Require(bytes.size()<=1024&&w.Physics().IsKinematicBody(w.RuntimeBody(id)),"saved kinematic body unavailable");w.Physics().PersistKinematic(a,w.RuntimeBody(id),capturedOriginDelta);a.Finish();if(pending){SaveArchive current;w.Physics().PersistKinematic(current,w.RuntimeBody(id));w.m_regionKinematicCommands[id]=std::move(current.bytes);}ok=true;}catch(const std::exception& e){error=e.what();}
 if(pending)w.m_regionPending.insert(id);
 return ok;
}
bool WorldPersistence::RestoreAnimation(RuntimeWorld& w,EntityId id,const std::string& bytes,std::string& error){
 // Private staged entities are exposed only to this owner-thread native fixup.
 // No simulation, callback or publication occurs in this lookup scope.
 bool pending=w.m_regionPending.erase(id)!=0;
 try{const bool extended=bytes.rfind("M95A",0)==0;SaveArchive a(extended?bytes.substr(4):bytes);InstanceAnimation(w,id,a);if(extended)AnimationObservation(w,id,a);a.Finish();if(pending)w.m_regionPending.insert(id);return true;}catch(const std::exception& e){if(pending)w.m_regionPending.insert(id);error=e.what();return false;}
}
void WorldPersistence::Animation(RuntimeWorld& w,SaveArchive& a){
 auto n=count(a,w.m_animationInstances.size());a.Require(n==w.m_animationInstances.size(),"incomplete skeletal records");std::set<EntityId> seen;
 for(uint32_t i=0;i<n;++i){EntityId id=0;RuntimeWorld::AnimationInstance* instance=nullptr;
  if(!a.reading){auto it=w.m_animationInstances.begin();std::advance(it,i);id=it->first;instance=&it->second;}
  a(id);if(a.reading)instance=w.RuntimeAnimation(id);a.Require(instance&&instance->asset&&seen.insert(id).second,"missing/duplicate skeletal participant");InstanceAnimation(w,id,a);
 }
 a(w.m_ragdollAutostarted);auto returning=count(a,w.m_ragdollReturns.size());std::map<EntityId,RuntimeWorld::RagdollReturn> returns;
 for(uint32_t i=0;i<returning;++i){EntityId id=0;RuntimeWorld::RagdollReturn r;if(!a.reading){auto it=w.m_ragdollReturns.begin();std::advance(it,i);id=it->first;r=it->second;}a(id,r.elapsed,r.duration);a.Require(r.duration>0&&r.elapsed>=0&&r.elapsed<=r.duration,"invalid saved articulation transition");a.Require(w.RuntimeAnimation(id)&&returns.emplace(id,r).second,"missing/duplicate articulation return");}if(a.reading)w.m_ragdollReturns=std::move(returns);
}
void WorldPersistence::Articulation(RuntimeWorld& w,SaveArchive& a){ArticulationExtended(w,a,1);}
void WorldPersistence::ArticulationExtended(RuntimeWorld& w,SaveArchive& a,unsigned version,std::string* deferred){
 std::set<EntityId> owners,bodies;auto n=count(a,w.m_ragdolls.size());for(uint32_t i=0;i<n;++i){EntityId id=0;RuntimeWorld::RagdollInstance r;
  if(!a.reading){auto it=w.m_ragdolls.begin();std::advance(it,i);id=it->first;r=it->second;}
  a(id);a.Require(owners.insert(id).second,"duplicate articulation owner");auto* animation=w.RuntimeAnimation(id);a.Require(animation&&animation->asset,"articulation missing skeleton");r.asset=animation->asset;
  transform(a,r.reference);a(r.rootLocalPosition);if(version>=3){a(r.physicalControlled,r.partial);auto countFlags=count(a,r.dynamic.size(),32);if(a.reading)r.dynamic.resize(countFlags);for(unsigned f=0;f<countFlags;++f){bool value=r.dynamic[f];a(value);r.dynamic[f]=value;}}auto bones=count(a,r.bodies.size(),1024);if(a.reading)r.bodies.resize(bones);
  for(auto& b:r.bodies){std::string key;if(!a.reading)key=SkeletonJointKey(r.asset->skeleton,b.node);a(key,b.parent,b.entity,b.offset,b.scale,b.orientation);if(a.reading){b.node=FindSkeletonJoint(r.asset->skeleton,key);b.body=w.RuntimeBody(b.entity);a.Require(b.node>=0&&b.body.IsValid()&&bodies.insert(b.entity).second,"invalid/duplicate saved articulation mapping");auto* e=w.FindEntity(b.entity);a.Require(e!=nullptr,"articulation body lacks entity record");e->transient=e->requiresFull=true;}}
  auto joints=count(a,r.joints.size(),1024);std::vector<JointHandle> restored;
  for(uint32_t j=0;j<joints;++j){JointSettings settings;EntityId bodyA=0,bodyB=0;if(!a.reading){JointState state;a.Require(w.Physics().GetJoint(r.joints.at(j),state),"stale articulated constraint");settings=state.settings;bodyA=w.EntityIdOfBody(settings.bodyA);bodyB=w.EntityIdOfBody(settings.bodyB);}a(bodyA,bodyB);constraint(a,settings,version);if(a.reading){settings.bodyA=w.RuntimeBody(bodyA);settings.bodyB=w.RuntimeBody(bodyB);a.Require(settings.bodyA.IsValid()&&settings.bodyB.IsValid(),"missing articulated joint body");auto joint=w.Physics().CreateJoint(settings);a.Require(joint.IsValid(),"articulated joint recreation failed");restored.push_back(joint);}}
  if(a.reading){a.Require(!r.physicalControlled||r.dynamic.size()==r.bodies.size(),"physical articulation flags mismatch");if(r.partial)for(size_t b=0;b<r.bodies.size();++b)if(!r.dynamic[b])w.Physics().SetBodyQueriesEnabled(r.bodies[b].body,false);r.joints=std::move(restored);const auto* d=w.RuntimeDefinition(id);a.Require(d&&d->ragdoll&&r.bodies.size()==d->ragdoll->bones.size(),"saved articulation definition mismatch");for(size_t b=0;b<r.bodies.size();++b){auto& mapped=r.bodies[b];a.Require(mapped.parent< int(b)&&mapped.parent>=-1,"invalid articulated parent");a.Require(FindSkeletonJoint(r.asset->skeleton,d->ragdoll->bones[b].joint)==mapped.node,"saved articulation joint mapping differs from definition");if(mapped.parent>=0&&d->ragdoll->bones[b].suppressParentCollision)w.Physics().SetPairCollisionEnabled(mapped.body,r.bodies[mapped.parent].body,false);}if(!d->ragdoll->selfCollision)for(auto& x:r.bodies)for(auto& y:r.bodies)if(x.entity<y.entity)w.Physics().SetPairCollisionEnabled(x.body,y.body,false);a.Require(w.m_ragdolls.emplace(id,std::move(r)).second,"duplicate articulation owner");}
 }
 // Ordinary joint owners can move/rotate. Converting native world frames
 // through their authored-relative scene representation is not bit reversible.
 // Version 5 retains physical settings, separately from disposable warm history.
 if(version>=5){
  // Refresh after articulation recreation. SetJoint below cannot replace
  // a handle or its participants, so the mapping is stable for this phase.
  w.SynchronizeJoints();
  std::vector<EntityId> ordinary;
  for(auto owner:w.m_jointOwners){
   auto it=w.m_runtimeJoints.find(owner);
   if(it!=w.m_runtimeJoints.end()&&it->second.IsValid())ordinary.push_back(owner);
  }
  auto joints=count(a,ordinary.size());a.Require(joints==ordinary.size(),"ordinary physical joint count differs");std::set<EntityId> seenJoints;
  for(uint32_t i=0;i<joints;++i){EntityId owner=0,bodyA=0,bodyB=0;JointSettings settings;
   if(!a.reading){owner=ordinary[i];JointState state;a.Require(w.Physics().GetJoint(w.m_runtimeJoints.at(owner),state),"missing ordinary physical joint");settings=state.settings;bodyA=w.EntityIdOfBody(settings.bodyA);bodyB=w.EntityIdOfBody(settings.bodyB);}
   a(owner,bodyA,bodyB);constraint(a,settings,2);
   a.Require(seenJoints.insert(owner).second&&std::binary_search(ordinary.begin(),ordinary.end(),owner),"unknown/duplicate ordinary physical joint");
   if(a.reading){JointState current;auto handle=w.m_runtimeJoints.at(owner);a.Require(w.Physics().GetJoint(handle,current)&&w.EntityIdOfBody(current.settings.bodyA)==bodyA&&w.EntityIdOfBody(current.settings.bodyB)==bodyB,"ordinary physical joint participants differ");settings.bodyA=w.RuntimeBody(bodyA);settings.bodyB=w.RuntimeBody(bodyB);a.Require(w.Physics().SetJoint(handle,settings),"invalid ordinary physical joint settings");}
  }
 }
 if(version>=4){
  std::string continuation;
  if(!a.reading){SaveArchive state;JointContinuation(w,state);continuation=std::move(state.bytes);}
  a(continuation);
  if(a.reading){a.Require(deferred!=nullptr,"joint continuation requires deferred fixup");*deferred=std::move(continuation);}
 }
}
void WorldPersistence::JointContinuation(RuntimeWorld& w,SaveArchive& a){
 struct Entry{bool articulated;EntityId owner;uint32_t index;JointHandle joint;};
 std::vector<Entry> entries;
 // Continuation can be deferred across other restore participants.
 w.SynchronizeJoints();
 for(auto id:w.m_jointOwners){
  auto it=w.m_runtimeJoints.find(id);
  if(it!=w.m_runtimeJoints.end()&&it->second.IsValid())entries.push_back({false,id,0,it->second});
 }
 for(const auto& [id,rig]:w.m_ragdolls)for(uint32_t index=0;index<rig.joints.size();++index)entries.push_back({true,id,index,rig.joints[index]});
 uint32_t n=uint32_t(entries.size());a(n);a.Require(n<=8192&&n==entries.size(),"joint continuation mapping count differs");
 std::set<std::tuple<bool,EntityId,uint32_t>> seen;
 for(uint32_t i=0;i<n;++i){bool articulated=false;EntityId owner=0,bodyA=0,bodyB=0;uint32_t index=0;JointHandle joint;
  if(!a.reading){auto e=entries.at(i);articulated=e.articulated;owner=e.owner;index=e.index;joint=e.joint;JointState state;a.Require(w.Physics().GetJoint(joint,state),"stale joint continuation");bodyA=w.EntityIdOfBody(state.settings.bodyA);bodyB=w.EntityIdOfBody(state.settings.bodyB);}
  a(articulated,owner,index,bodyA,bodyB);a.Require(owner&&bodyA&&seen.insert({articulated,owner,index}).second,"invalid/duplicate joint continuation mapping");
  if(a.reading){auto found=std::find_if(entries.begin(),entries.end(),[&](const auto& e){return e.articulated==articulated&&e.owner==owner&&e.index==index;});a.Require(found!=entries.end(),"missing joint continuation mapping");joint=found->joint;JointState state;a.Require(w.Physics().GetJoint(joint,state)&&w.EntityIdOfBody(state.settings.bodyA)==bodyA&&w.EntityIdOfBody(state.settings.bodyB)==bodyB,"joint continuation body identity differs");}
  w.Physics().PersistJointContinuation(a,joint);
 }
}
void WorldPersistence::PhysicalAnimation(RuntimeWorld& w,SaveArchive& a,unsigned version){
 auto records=count(a,w.m_physicalAnimations.size());std::set<EntityId> seen;
 for(unsigned i=0;i<records;++i){EntityId id=0;PhysicalAnimationState state;
  if(!a.reading){auto it=w.m_physicalAnimations.begin();std::advance(it,i);id=it->first;state=it->second;}
  a(id,state.mode,state.motorWasEnabled,state.rebuild);bool pending=state.pending.has_value();a(pending);
  a.Require(int(state.mode)>=0&&int(state.mode)<=3&&seen.insert(id).second,"invalid/duplicate physical animation state");
  if(pending){PhysicalAnimationRequest request;if(!a.reading)request=*state.pending;a(request.mode,request.fade,request.motorHandoff,request.resumeMotor);bool placement=request.placement.has_value();a(placement);if(placement){PhysicalAnimationPlacement p;if(!a.reading)p=*request.placement;a(p.position,p.rotation);request.placement=p;}
   if(version>=3){
    bool guarded=request.maxRecoveryDistance.has_value();
    a(guarded);
    if(guarded){float limit=request.maxRecoveryDistance.value_or(0);a(limit);request.maxRecoveryDistance=limit;}
   }
   std::string error;a.Require(ValidPhysicalAnimationRequest(request,error),"invalid physical transition: "+error);state.pending=request;}
  if(a.reading){auto* d=w.RuntimeDefinition(id);auto* animation=w.RuntimeAnimation(id);a.Require(d&&d->ragdoll&&animation&&animation->asset,"missing physical animation owner");if(state.mode!=PhysicalAnimationMode::Animation){auto rig=w.m_ragdolls.find(id);a.Require(rig!=w.m_ragdolls.end()&&rig->second.physicalControlled,"missing physical articulation");a.Require(rig->second.partial==(state.mode==PhysicalAnimationMode::Partial),"physical authority mismatch");}state.observedAsset=animation->asset;state.previousReferenceWorld.clear();state.recentReferenceWorld.clear();state.motionDt=0;w.m_physicalAnimations[id]=std::move(state);}
 }
}
void WorldPersistence::PhysicalBalance(RuntimeWorld& w,SaveArchive& a){
 auto records=count(a,w.m_balances.size(),128);std::set<EntityId> seen;
 for(unsigned i=0;i<records;++i){EntityId id=0;RuntimeWorld::BalanceRuntime restored;auto* state=&restored;
  if(!a.reading){auto it=w.m_balances.begin();std::advance(it,i);id=it->first;state=&it->second;}
  a(id,state->configured,state->diagnostic);a.Require(seen.insert(id).second&&state->diagnostic.size()<=512,"duplicate/invalid balance record");
  auto* d=w.RuntimeDefinition(id);a.Require(d&&d->ragdoll&&d->ragdoll->balance,"saved balance owner/configuration unavailable");
  bool pending=state->pending.has_value();a(pending);if(pending){RuntimeWorld::BalanceRequest request;if(!a.reading)request=*state->pending;a(request.task,request.stepping,request.effort,request.motorHandoff);a.Require(request.task==BalanceTask::Stand||request.task==BalanceTask::Recover,"invalid saved balance request");state->pending=request;}
  if(state->configured){std::string error;if(a.reading){a.Require(w.BuildPhysicalBalance(id,state->controller,error),"saved balance mapping invalid: "+error);state->asset=w.m_ragdolls.at(id).asset;}
   state->controller.PersistHistory(a,[&](BodyHandle body){return w.EntityIdOfBody(body);},[&](uint64_t entity){return w.RuntimeBody(entity);});
  }
  if(a.reading){a.Require(!state->configured||w.m_physicalAnimations.count(id),"saved balance lacks physical authority participant");w.m_balances.emplace(id,std::move(restored));}
 }
}
void WorldPersistence::Navigation(RuntimeWorld& w,SaveArchive& a){
 std::vector<EntityId> ids;for(auto& o:w.ScriptObjects())if(o.navigationAgent&&o.navigationAgent->enabled)ids.push_back(o.id);auto expected=ids.size();a(ids);a.Require(ids.size()==expected,"incomplete saved navigation agents");
 std::set<EntityId> seen;for(auto id:ids){a.Require(seen.insert(id).second,"duplicate navigation agent");auto* state=w.Navigation().Agent(id);a.Require(state!=nullptr,"missing saved navigation agent");a(state->stopped,state->hasDestination,state->destination,state->onLink,state->elapsed);
  SceneObjectId link=0;glm::vec3 start{0},end{0};if(!a.reading&&state->onLink){a.Require(state->corner<state->path.corners.size(),"navigation link cursor invalid");auto& c=state->path.corners[state->corner];link=c.link;start=c.position;end=c.linkEnd;}a(link,start,end);
  if(a.reading){state->path={};state->corner=0;state->steering={};state->remaining=0;if(state->onLink){auto* d=w.RuntimeDefinition(link);a.Require(d&&d->navigationLink&&d->navigationLink->enabled,"required navigation link unavailable");state->path.status=NavigationPath::Status::Complete;state->path.corners.push_back({start,link,end});}else if(state->hasDestination)state->elapsed=1e10f;}
 }
}
void WorldPersistence::Audio(RuntimeWorld& w,SaveArchive& a){
 auto n=count(a,w.m_audioEmitters.size(),128);a.Require(n==w.m_audioEmitters.size(),"incomplete audio records");std::set<EntityId> seen;for(uint32_t i=0;i<n;++i){EntityId id=0;RuntimeWorld::AudioResume resume;bool hasVelocity=false;glm::vec3 velocity{0};
  if(!a.reading){auto& emitter=w.m_audioEmitters.at(i);id=emitter.id;resume.requested=emitter.wantPlay;hasVelocity=emitter.explicitVelocity.has_value();if(hasVelocity)velocity=*emitter.explicitVelocity;AudioVoiceSnapshot voice;bool available=w.m_audioSystem&&w.m_audioSystem->Snapshot(emitter.voice,voice);a.Require(!emitter.settings.enabled||!emitter.wantPlay||available,"entity "+std::to_string(id)+" audio source not ready; retry after prefill");if(available){a.Require(!voice.seeking,"entity "+std::to_string(id)+" audio seek pending; retry after seek commits");a.Require(voice.error.empty(),"required audio source failed");resume.time=voice.positionSeconds;resume.state=voice.state;resume.groupGain=voice.groupGain;resume.fadeFrames=voice.groupFadeFrames;}}
  a(id,resume.time,resume.state,resume.requested,resume.groupGain,resume.fadeFrames,hasVelocity,velocity);a.Require(seen.insert(id).second&&resume.groupGain>=0&&resume.groupGain<=1,"duplicate/invalid voice control state");a.Require(resume.time>=0&&int(resume.state)>=0&&int(resume.state)<=3,"invalid saved voice state");if(a.reading){a.Require(w.RuntimeDefinition(id)&&w.RuntimeDefinition(id)->audioEmitter,"unknown saved audio source");w.m_audioResume[id]=resume;w.SetAudioVelocity(id,hasVelocity?std::optional<glm::vec3>(velocity):std::nullopt);}
 }
 // Master/device gain is a current-machine preference, never overwritten.
 std::set<std::string> groupNames;auto groups=w.audioGroups.groups;uint32_t size=uint32_t(groups.size());a(size);a.Require(size<=16,"saved audio group limit");for(uint32_t i=0;i<size;++i){std::string name;AudioGroupSettings settings;if(!a.reading){auto it=groups.begin();std::advance(it,i);name=it->first;settings=it->second;if(w.m_audioSystem)w.m_audioSystem->GetGroup(name,settings);}a(name,settings.gain,settings.mute,settings.paused);a.Require(groupNames.insert(name).second&&groups.count(name)&&name!="master"&&settings.gain>=0&&settings.gain<=1,"invalid saved project audio group");if(a.reading)w.audioGroups.groups[name]=settings;}
}
bool WorldPersistence::Capture(RuntimeWorld& world,std::map<std::string,SaveChunk>& chunks,std::string& error) {
 if(world.NetworkIfLoaded() && world.NetworkIfLoaded()->Active()){
  error="Close the network session before saving";return false;
 }
 std::map<std::string,SaveChunk> prepared;
 if(!CapturePrepared(world,prepared,error))return false;
 chunks.swap(prepared);
 return true;
}
bool WorldPersistence::CaptureDedicated(RuntimeWorld& world,std::map<std::string,SaveChunk>& chunks,std::string& error){
 const auto* session=world.NetworkIfLoaded();
 if(!session || !session->LaunchOptions().dedicated || session->Mode()!="host" ||
    session->Status()!="listening"){
  error="checkpoint requires a listening dedicated host";return false;
 }
 return CapturePrepared(world,chunks,error);
}
bool WorldPersistence::CapturePrepared(RuntimeWorld& w,std::map<std::string,SaveChunk>& chunks,std::string& error){if(w.Scripts()&&w.Scripts()->HasReloaded()){error="script session was reloaded; Stop and Play before saving a compatible baseline";return false;}JUDAS_PROFILE_SCOPE("Save capture");if(!Prepare(w,error))return false;try{chunks.clear();
 const auto retiredCameras=RetiredCameraReferences(w,[&](auto id){return IncludesEntity(w,id);});
 // Store provenance separately from flattened, mutable world definitions.
 // No connection, session entry or observer state belongs in a checkpoint.
 std::map<EntityId,AssetId> origins;
 for(const auto& [id,asset]:w.m_spawnedPrefabs)
  if(IncludesEntity(w,id))origins.emplace(id,asset);
 if(!origins.empty()){
  SaveArchive a;
  count(a,origins.size());
  for(auto& entry:origins){auto id=entry.first;a(id,entry.second);}
  chunks["spawn-origins"]={1,std::move(a.bytes)};
 }
 if(!retiredCameras.empty()) {
  SaveArchive a;auto n=count(a,retiredCameras.size());(void)n;
  for(auto id:retiredCameras){auto value=id;a(value);}
  chunks["retired-render-cameras"]={1,std::move(a.bytes)};
 }
 auto spriteContent=SpriteContent(w,[&](auto id){return IncludesEntity(w,id);});if(!spriteContent.empty())chunks["sprite-content"]={1,spriteContent};if(w.m_runtimeTerrain&&!w.m_runtimeTerrain->Owners().empty()){SaveArchive a;auto owners=w.m_runtimeTerrain->Owners();uint32_t n=uint32_t(owners.size());a(n);for(auto id:owners){std::string data;if(!w.CaptureRuntimeTerrain(id,data,error))return false;a(id,data);}chunks["runtime-terrain"]={1,std::move(a.bytes)};}if(!w.m_weather.empty()){SaveArchive a;uint32_t n=uint32_t(w.m_weather.size());a(n);for(const auto& [owner,_]:w.m_weather){auto id=owner;std::string record;if(!w.CaptureWeather(id,record,error))return false;a(id,record);}chunks["weather"]={1,std::move(a.bytes)};}if(!w.m_planets.empty()){SaveArchive a;uint32_t n=uint32_t(w.m_planets.size());a(n);for(auto& [id,planet]:w.m_planets){auto focus=planet->CollisionFocus();bool ready=focus.has_value();glm::dvec3 point=focus.value_or(glm::dvec3(0));auto savedId=id;a(savedId,ready,point);}chunks["planets"]={1,std::move(a.bytes)};}const std::vector<std::pair<std::string,void(*)(RuntimeWorld&,SaveArchive&)>> participants={{"entities",Entities},{"motors",Motors},{"animation",Animation},{"articulation",Articulation},{"navigation",Navigation},{"audio",Audio}};for(auto& [name,fn]:participants){ProfileScope participant(PerformanceProfiler::Get().Intern("Save capture "+name));SaveArchive a;unsigned version=name=="entities"?2:1;
 if(name=="articulation")for(const auto& [_,r]:w.m_ragdolls)for(auto joint:r.joints){JointState state;if(w.Physics().GetJoint(joint,state)&&state.settings.rotationalResistance)version=2;}
 if(name=="articulation"&&std::any_of(w.m_ragdolls.begin(),w.m_ragdolls.end(),[](const auto& r){return r.second.physicalControlled;}))version=3;
 if(name=="articulation"&&(!w.m_jointOwners.empty()||std::any_of(w.m_ragdolls.begin(),w.m_ragdolls.end(),[](const auto& r){return !r.second.joints.empty();})))version=4;
 if(name=="articulation"&&!w.m_jointOwners.empty())version=5;
 if(name=="articulation")ArticulationExtended(w,a,version);else fn(w,a);chunks[name]={version,std::move(a.bytes)};}
 if(w.GridWater()){SaveArchive water;const auto version=w.GridWater()->PersistenceVersion();w.GridWater()->Persist(water,version);chunks["grid-water"]={version,std::move(water.bytes)};}
 if(std::any_of(w.m_animationInstances.begin(),w.m_animationInstances.end(),[](const auto& item){return NeedsAnimationObservation(item.second);})){SaveArchive observations;auto n=count(observations,w.m_animationInstances.size());(void)n;for(auto& [id,_]:w.m_animationInstances){auto owner=id;observations(owner);AnimationObservation(w,id,observations);}chunks["animation-observations"]={1,std::move(observations.bytes)};}
 // Conditional participant leaves existing saves and default authored scenes
 // unchanged. Physical state is restored first; this record reinstates durable
 // intent without synthesizing a previous displacement or CCD history.
 std::vector<EntityId> kinematicIds;for(const auto& o:w.ScriptObjects())if(w.Physics().IsKinematicBody(w.RuntimeBody(o.id))&&!w.IsTransientEntity(o.id))kinematicIds.push_back(o.id);
 if(!kinematicIds.empty()){SaveArchive motions;auto n=count(motions,kinematicIds.size());for(unsigned i=0;i<n;++i){auto id=kinematicIds[i];motions(id);w.Physics().PersistKinematic(motions,w.RuntimeBody(id),{},true);}chunks["kinematic-motion"]={2,std::move(motions.bytes)};}
 if(ReliableParticleParticipant(w)){SaveArchive observations;w.PersistParticleImpacts(observations);chunks["particle-impacts"]={1,std::move(observations.bytes)};}
 if(!w.m_wheelOwners.empty()){SaveArchive wheels;Wheels(w,wheels);chunks["wheels"]={1,std::move(wheels.bytes)};}
 if(!w.m_powertrainOwners.empty()){SaveArchive trains;Powertrains(w,trains);chunks["powertrains"]={1,std::move(trains.bytes)};}
 if(!w.m_balances.empty()){SaveArchive balanceState;PhysicalBalance(w,balanceState);chunks["physical-balance"]={1,std::move(balanceState.bytes)};}
 if(!w.m_physicalAnimations.empty()){
  const bool guarded=std::any_of(w.m_physicalAnimations.begin(),w.m_physicalAnimations.end(),
      [](const auto& entry){const auto& p=entry.second.pending;return p && p->maxRecoveryDistance;});
  const unsigned version=guarded?3u:(w.m_balances.empty()?1u:2u);
  SaveArchive physicalState;
  PhysicalAnimation(w,physicalState,version);
  if(version>=2){std::vector<EntityId> balanceOwners;for(const auto& [id,_]:w.m_balances)balanceOwners.push_back(id);physicalState(balanceOwners);}chunks["physical-animation"]={version,std::move(physicalState.bytes)};}if(!w.m_deformableOwners.empty()){SaveArchive deforms;Deformables(w,deforms);chunks["deformables"]={7u,std::move(deforms.bytes)};}
 // Contacts and sleep must retain the same physical owners as the entity
 // participant. Mapped articulation bodies are engine-transient but remain
 // required by their durable owner; ordinary explicitly excluded actors do not.
 auto *terrain=w.m_runtimeTerrain && w.m_runtimeTerrain->HasLandscapes()?w.m_runtimeTerrain.get():nullptr;
 ContactOwners owners(w,terrain);
 const auto includeBody=[&](BodyHandle h){
     if(terrain) if(auto id=terrain->OwnerOf(h))
         return IncludesEntity(w,id) && !owners.Page(h).empty(); // runtime road cooks have no page
     for(const auto& [_,planet]:w.m_planets) if(planet->Owns(h)) return false;
     return IncludesEntity(w,w.EntityIdOfBody(h));
 };
 // Contacts 1/2 carry touch pairs without/with the completed joint publication.
 // Versions 3/4 append warm history. V5 prefixes that layout with a local
 // owner table so page references never reserve or shadow an entity ID.
 SaveArchive contacts;
 auto identity=[&](BodyHandle h){return owners.Identity(h);};
 auto resolve=[&](uint64_t id){return owners.Resolve(id);};
 const bool joints=chunks.at("articulation").version>=4;
 w.Physics().PersistTouches(contacts,identity,resolve,includeBody);
 if(joints)w.Physics().PersistCompletedContactObservations(contacts,identity,resolve,includeBody);
 const bool warm=w.Physics().PersistContactHistory(contacts,identity,resolve,includeBody);
 uint32_t layout=(joints?2u:1u)+(warm?2u:0u);
 if(!owners.handles.empty()){
     SaveArchive header;
     header(layout);
     owners.Table(header);
     header.Require(header.bytes.size()+contacts.bytes.size()<=SaveArchive::Limit,"saved contacts exceed budget");
     contacts.bytes.insert(0,header.bytes);
     layout=5;
 }
 chunks["contacts"]={layout,std::move(contacts.bytes)};
 SaveArchive sleeping;std::vector<BodyHandle> sleepBodies;
 for(auto h:w.Physics().AliveBodies())if(w.Physics().IsDynamicBody(h)&&w.EntityIdOfBody(h)&&includeBody(h))sleepBodies.push_back(h);
 auto sleepCount=count(sleeping,sleepBodies.size());for(uint32_t i=0;i<sleepCount;++i){auto id=w.EntityIdOfBody(sleepBodies[i]);sleeping(id);w.Physics().PersistSleep(sleeping,sleepBodies[i]);}
 chunks["sleep"]={1,std::move(sleeping.bytes)};
 SaveArchive scripts;
 auto records=w.Scripts()?w.Scripts()->Capture(true):std::vector<ScriptStateRecord>{};
 for(auto& o:w.ScriptObjects())if(!w.IsTransientEntity(o.id))for(auto& slot:o.scripts)if(slot.enabled){
  scripts.Require(std::any_of(records.begin(),records.end(),[&](const auto& r){return r.entity==o.id&&r.slot==slot.id;}),"required script instance not initialized: entity "+std::to_string(o.id)+" slot "+std::to_string(slot.id)+"; retry after lifecycle boundary");
 }
 records.erase(std::remove_if(records.begin(),records.end(),[&](const auto& r){return w.IsTransientEntity(r.entity);}),records.end());
 auto n=count(scripts,records.size(),4096);
 for(uint32_t i=0;i<n;++i){
  auto& r=records[i];
  std::string reason;
  // Capture(true) uses an empty sentinel for both failures. Parsing that
  // sentinel as JSON would hide the slot fault behind a syntax error.
  if(r.json.empty()){
   reason=w.Scripts()->InspectPhase(r.entity,r.slot)==ScriptInstancePhase::Faulted
       ? "slot faulted (see script diagnostics)"
       : "this.state must be bounded plain JSON (exclude promises and live tasks)";
  }else if(ScriptSystem::ValidateJson(r.json,reason)){
   scripts(r.entity,r.slot,r.json);
   continue;
  }
  throw std::runtime_error("required script state capture failed: entity "+std::to_string(r.entity)+
                           " slot "+std::to_string(r.slot)+": "+reason);
 }
 chunks["scripts"]={1,std::move(scripts.bytes)};
 if(w.view&&(w.view->nearPlane!=.1f||w.view->farPlane!=500.f||w.view->lens!=CameraLens{})){SaveArchive v;v(w.view->nearPlane,w.view->farPlane);if(w.view->lens!=CameraLens{})v(w.view->lens);chunks["view-projection"]={w.view->lens==CameraLens{}?1u:2u,std::move(v.bytes)};}return true;}catch(const std::exception& e){error=e.what();return false;}}
bool WorldPersistence::SceneFrom(const std::map<std::string,SaveChunk>& chunks,Scene& scene,std::string& error){try{auto it=chunks.find("entities");if(it==chunks.end()||(it->second.version!=1&&it->second.version!=2))throw std::runtime_error("required entity participant missing/newer");SaveArchive a(it->second.data);std::string text;a(text);std::istringstream scan(text);std::string line;size_t objects=0;while(std::getline(scan,line)){std::istringstream tokens(line);std::string keyword;tokens>>keyword;if(keyword=="object"&&++objects>8192)throw std::runtime_error("snapshot entity limit before scene allocation");}if(!LoadSceneFromString(text,scene,error))return false;return true;}catch(const std::exception& e){error=e.what();return false;}}
bool WorldPersistence::Prepare(RuntimeWorld& w,std::string& error){
 error.clear();
 // Diagnose unsupported ownership before creating lazy participants or touching
 // a caller's existing snapshot. Live-origin support does not imply save support.
 for(const auto& object:w.ScriptObjects())if(const auto* component=UnsupportedSnapshotComponent(object)){
  error="entity "+std::to_string(object.id)+" component "+component+": no modern slot participant; separate legacy contract only";
  return false;
 }

 if(!w.PrepareParticlePersistence(error))return false;
 if(w.GridWater()&&!w.GridWater()->Error().empty()){error=w.GridWater()->Error();return false;}
 if(w.m_runtimeTerrain&&!w.m_runtimeTerrain->ReadyToSave()){error="loading";return false;}
 // A boot/menu save can precede the first fixed step. Materialize normal lazy
 // participants without advancing motion or rebuilding existing navigation.
 for(const auto& o:w.ScriptObjects()){
  if(IncludesEntity(w,o.id)&&o.render&&o.render->spritePlayback){std::string detail;auto sheet=w.Resources()?w.Resources()->GetSpriteSheet(o.render->spritePlayback->sheet,detail):nullptr;if(!sheet){error=detail.empty()?"sprite sheet resource unavailable":detail;return false;}}
  if(!w.FindEntity(o.id)){
   EntityRecord record;record.id=o.id;record.name=o.name;record.definition=o;
   record.authored=true;record.requiresFull=true;record.state.position=o.transform.position;
   record.state.rotation=o.transform.rotation;record.slot=std::numeric_limits<std::size_t>::max();
   w.m_extraEntities.push_back(std::move(record));
  }
  if(o.characterMotor)w.RuntimeCharacter(o.id);
  if(o.wheel)w.RuntimeWheel(o.id);
  if(o.powertrain)w.RuntimePowertrain(o.id);
  if(o.deformable){auto* deform=w.RuntimeDeformable(o.id,error);if(!deform||!deform->error.empty()){if(deform)error="required deformable solve failed: "+deform->error;return false;}if(!w.m_restoreConstruction&&deform->asset->fracture&&deform->asset->fracture->rigid&&!w.PrepareRigidFracture(o.id,error))return false;}
  if(o.navigationAgent&&o.navigationAgent->enabled&&!w.Navigation().Agent(o.id))w.Navigation().RegisterAgent(o.id);
 }
 for(auto& o:w.ScriptObjects())if(w.m_restoreConstruction&&o.navigationSurface&&o.navigationSurface->enabled&&!o.landscape&&w.Resources()){
  auto data=w.Resources()->GetNavigation(o.navigationSurface->asset,error);if(!data){if(error.empty())error="loading";return false;}
  if(!w.Navigation().LoadSurface(o.id,o.transform,data,error))return false;
 }
 if(w.m_restoreConstruction)w.Navigation().Update(w,0);
 if(!w.m_restoreConstruction)for(const auto& source:w.m_audioEmitters)if(source.settings.enabled&&source.wantPlay){
  if(!w.m_audioSystem){error="entity "+std::to_string(source.id)+": persistent audio service unavailable";return false;}
  AudioVoiceSnapshot voice;bool available=w.m_audioSystem->Snapshot(source.voice,voice);
  if(!source.error.empty()&&source.error!="loading"){error="entity "+std::to_string(source.id)+" audio: "+source.error;return false;}
  if(!voice.error.empty()){error="entity "+std::to_string(source.id)+" audio: "+voice.error;return false;}
  // Region publication may introduce a voice between the request and capture.
  // Defer the ENTIRE snapshot until its ordinary prefill/seek has committed.
  if(!available||!voice.ready||voice.seeking){error="loading";return false;}
 }
 for(auto id:w.m_animationOwners){auto* v=w.RuntimeAnimation(id);if(!v||!v->asset){auto* d=w.RuntimeDefinition(id);auto* resources=w.Resources();if(d&&d->render&&resources&&resources->StateOf(d->render->meshAsset)==ResourceState::Failed){error="required skeleton "+std::to_string(id)+": "+resources->ErrorOf(d->render->meshAsset);return false;}error="loading";return false;}}return true;}
bool WorldPersistence::Restore(RuntimeWorld& w,const std::map<std::string,SaveChunk>& chunks,std::string& error){if(w.NetworkIfLoaded()&&w.NetworkIfLoaded()->Active()){error="Close the network session before loading";return false;}JUDAS_PROFILE_SCOPE("Save restoration");try{
 if(auto it=chunks.find("spawn-origins");it!=chunks.end()){
  SaveArchive a(it->second.data);
  a.Require(it->second.version==1,"unsupported spawn provenance version");
  auto n=count(a,0);
  std::set<AssetId> checked;
  for(uint32_t i=0;i<n;++i){
   EntityId id=0;AssetId asset;a(id,asset);
   const auto* d=w.RuntimeDefinition(id);
   a.Require(id>=kRuntimeEntityIdBase&&d&&!d->parent&&w.m_spawnedPrefabs.emplace(id,asset).second,
             "invalid or duplicate spawned root");
   if(checked.insert(asset).second){
    Scene source;std::string issue;
    a.Require(w.Resources()&&w.Resources()->Assets()&&LoadPrefab(*w.Resources()->Assets(),asset,source,issue)&&
              source.Objects().size()==1,"missing or incompatible saved spawn prefab");
   }
  }
  a.Finish();
 }
 if(auto it=chunks.find("retired-render-cameras");it!=chunks.end()) {
  SaveArchive a(it->second.data);a.Require(it->second.version==1,"newer retired-camera state");
  uint32_t n=0;a(n);a.Require(n>0&&n<=8192,"retired camera identity limit");
  std::set<EntityId> seen;
  for(uint32_t i=0;i<n;++i) {
   EntityId id=0;a(id);const auto* object=w.RuntimeDefinition(id);
   a.Require(seen.insert(id).second&&object&&object->renderCamera&&!object->renderCamera->enabled&&
             !object->body&&!object->render&&object->scripts.empty(),"invalid retired camera placeholder");
   std::string detail;a.Require(w.DestroyEntity(id,&detail),"retired camera restoration: "+detail);
  }
  a.Finish();
 }

 const bool needsParticleImpacts=ReliableParticleParticipant(w);
 const auto particleChunk=chunks.find("particle-impacts");
 if(needsParticleImpacts?(particleChunk==chunks.end()||particleChunk->second.version!=1):particleChunk!=chunks.end())
  throw std::runtime_error("reliable particle impact participant missing/newer/unexpected");
 const auto spriteContent=SpriteContent(w,[&](auto id){return IncludesEntity(w,id);});auto spriteChunk=chunks.find("sprite-content");
 if(spriteContent.empty()?spriteChunk!=chunks.end():(spriteChunk==chunks.end()||spriteChunk->second.version!=1||spriteChunk->second.data!=spriteContent))throw std::runtime_error("sprite sheet content changed; migrate the save explicitly before restoration");
if(auto it=chunks.find("runtime-terrain");it!=chunks.end()){if(it->second.version!=1)throw std::runtime_error("newer runtime terrain participant");SaveArchive a(it->second.data);uint32_t n=0;a(n);a.Require(n<=8,"runtime terrain owner bound");std::set<EntityId> seen;for(uint32_t i=0;i<n;++i){EntityId id=0;std::string data;a(id,data);a.Require(seen.insert(id).second&&data.size()<=TerrainV2::MaximumSnapshotBytes,"invalid runtime terrain record");a.Require(w.LiveTerrain().Restore(id,data,error),"runtime terrain restoration: "+error);}a.Finish();}if(!w.m_weather.empty()){auto it=chunks.find("weather");if(it==chunks.end()||it->second.version!=1)throw std::runtime_error("required weather state missing/newer");SaveArchive a(it->second.data);uint32_t n=0;a(n);a.Require(n==w.m_weather.size(),"weather owner count mismatch");std::set<EntityId> seen;for(uint32_t i=0;i<n;++i){EntityId id=0;std::string record;a(id,record);a.Require(w.m_weather.count(id)&&seen.insert(id).second,"invalid/duplicate weather owner");std::string detail;a.Require(w.RestoreWeather(id,record,detail),"weather continuation: "+detail);}a.Finish();}else if(chunks.count("weather"))throw std::runtime_error("unexpected weather participant");if(!w.m_planets.empty()){auto it=chunks.find("planets");if(it==chunks.end()||it->second.version!=1)throw std::runtime_error("required planet collision interest missing/newer");SaveArchive a(it->second.data);uint32_t n=0;a(n);a.Require(n==w.m_planets.size(),"planet owner count mismatch");std::set<EntityId> seen;for(uint32_t i=0;i<n;++i){EntityId id=0;bool ready=false;glm::dvec3 focus{0};a(id,ready,focus);a.Require(w.m_planets.count(id)&&seen.insert(id).second,"invalid planet owner");if(ready){std::string e;a.Require(w.m_planets.at(id)->Collision(focus,w.Settings().worldOrigin),"saved planet collision preparation failed: "+e);}}a.Finish();}std::string deferredJointContinuation;bool hasJointContinuation=false;const std::vector<std::pair<std::string,void(*)(RuntimeWorld&,SaveArchive&)>> participants={{"entities",Entities},{"motors",Motors},{"animation",Animation},{"articulation",Articulation},{"navigation",Navigation},{"audio",Audio}};for(auto& [name,fn]:participants){auto it=chunks.find(name);if(it==chunks.end()||(it->second.version!=1&&!(name=="entities"&&it->second.version==2)&&!(name=="articulation"&&(it->second.version==2||it->second.version==3||it->second.version==4||it->second.version==5))))throw std::runtime_error("required participant missing/newer: "+name);ProfileScope participant(PerformanceProfiler::Get().Intern("Save restore "+name));SaveArchive a(it->second.data);if(name=="articulation"){ArticulationExtended(w,a,it->second.version,&deferredJointContinuation);hasJointContinuation=it->second.version>=4;}else if(name=="entities")EntitiesExtended(w,a,it->second.version);else fn(w,a);a.Finish();}
 if(!w.m_wheelOwners.empty()){auto it=chunks.find("wheels");if(it==chunks.end()||it->second.version!=1)throw std::runtime_error("required wheel participant missing/newer");SaveArchive wheels(it->second.data);Wheels(w,wheels);wheels.Finish();}
 if(!w.m_powertrainOwners.empty()){auto it=chunks.find("powertrains");if(it==chunks.end()||it->second.version!=1)throw std::runtime_error("required powertrain participant missing/newer");SaveArchive trains(it->second.data);Powertrains(w,trains);trains.Finish();}
 if(w.GridWater()){auto it=chunks.find("grid-water");if(it==chunks.end()||(it->second.version!=1&&it->second.version!=2))throw std::runtime_error("required grid-water participant missing/newer");SaveArchive water(it->second.data);w.GridWater()->Persist(water,it->second.version);water.Finish();}else if(chunks.count("grid-water"))throw std::runtime_error("unexpected grid-water participant");
 std::set<EntityId> restoredKinematics;
 if(auto it=chunks.find("kinematic-motion");it!=chunks.end()){if(it->second.version!=1&&it->second.version!=2)throw std::runtime_error("newer kinematic motion participant");SaveArchive motions(it->second.data);auto n=count(motions,0);for(unsigned i=0;i<n;++i){EntityId id=0;motions(id);auto h=w.RuntimeBody(id);motions.Require(w.Physics().IsKinematicBody(h)&&restoredKinematics.insert(id).second,"saved kinematic body unavailable/duplicate");w.Physics().PersistKinematic(motions,h,{},it->second.version==2);}motions.Finish();}
 for(const auto& o:w.ScriptObjects())if(w.Physics().IsKinematicBody(w.RuntimeBody(o.id))&&!w.IsTransientEntity(o.id)&&!restoredKinematics.count(o.id))throw std::runtime_error("required kinematic command record missing");
 std::vector<EntityId> requiredBalances;
 if(auto it=chunks.find("animation-observations");it!=chunks.end()){if(it->second.version!=1)throw std::runtime_error("newer animation observations");SaveArchive observations(it->second.data);auto n=count(observations,0);observations.Require(n==w.m_animationInstances.size(),"animation observation owner mismatch");std::set<EntityId> seen;for(unsigned i=0;i<n;++i){EntityId id=0;observations(id);observations.Require(seen.insert(id).second,"duplicate animation observation owner");AnimationObservation(w,id,observations);}observations.Finish();}
 if(auto it=chunks.find("physical-animation");it!=chunks.end()){if(it->second.version<1||it->second.version>3)throw std::runtime_error("newer physical animation participant");SaveArchive physicalState(it->second.data);PhysicalAnimation(w,physicalState,it->second.version);if(it->second.version>=2){auto requiredCount=count(physicalState,0,128);requiredBalances.resize(requiredCount);for(auto& owner:requiredBalances)physicalState(owner);}physicalState.Finish();}
 if(auto it=chunks.find("physical-balance");it!=chunks.end()){if(it->second.version!=1)throw std::runtime_error("newer physical balance participant");SaveArchive balanceState(it->second.data);PhysicalBalance(w,balanceState);balanceState.Finish();}
 if(requiredBalances.size()!=w.m_balances.size())throw std::runtime_error("required physical balance participant missing/incomplete");
 std::set<EntityId> requiredBalanceOwners;
 for(auto id:requiredBalances)if(!requiredBalanceOwners.insert(id).second||!w.m_balances.count(id))throw std::runtime_error("required physical balance owner missing/duplicate");
 if(!w.m_deformableOwners.empty()){auto it=chunks.find("deformables");if(it==chunks.end()||it->second.version!=7)throw std::runtime_error("required current V2 deformable participant7 missing/unsupported");SaveArchive a(it->second.data);Deformables(w,a);a.Finish();}
 // Mechanical transmission availability is derived from restored material
 // topology, never from an observation captured before its owner restored.
 w.PublishPowertrainConnections();
 if(hasJointContinuation){SaveArchive state(deferredJointContinuation);JointContinuation(w,state);state.Finish();}
 if(auto it=chunks.find("sleep");it!=chunks.end()){if(it->second.version!=1)throw std::runtime_error("newer sleep participant");SaveArchive sleeping(it->second.data);auto n=count(sleeping,0);std::set<EntityId> seen;for(uint32_t i=0;i<n;++i){EntityId id=0;sleeping(id);auto h=w.RuntimeBody(id);sleeping.Require(w.Physics().IsDynamicBody(h)&&seen.insert(id).second,"saved sleep body unavailable/duplicate");w.Physics().PersistSleep(sleeping,h);}sleeping.Finish();}
if(needsParticleImpacts){SaveArchive observations(particleChunk->second.data);w.PersistParticleImpacts(observations);observations.Finish();}
for(auto name:{"scripts","contacts"}){auto it=chunks.find(name);if(it==chunks.end()||it->second.version<1||it->second.version>(std::string(name)=="contacts"?5u:1u))throw std::runtime_error("required participant missing/newer");SaveArchive a(it->second.data);if(std::string(name)=="contacts"){
 auto version=it->second.version;
 ContactOwners owners(w,version==5?w.m_runtimeTerrain.get():nullptr);
 if(version==5){
     a(version);
     a.Require(version>=1&&version<=4,"invalid indexed contact layout");
     owners.Table(a);
 }
 a.Require(hasJointContinuation==(version==2||version==4),"required joint/contact continuation pair missing");
 auto identity=[&](BodyHandle h){return owners.Identity(h);};
 auto resolve=[&](uint64_t id){return owners.Resolve(id);};
 w.Physics().PersistTouches(a,identity,resolve);
 if(hasJointContinuation)w.Physics().PersistCompletedContactObservations(a,identity,resolve);
 if(version>=3)w.Physics().PersistContactHistory(a,identity,resolve);
 a.Require(owners.used.size()==owners.handles.size(),"unused saved contact owner");
}else {std::vector<ScriptStateRecord> scripts;std::set<std::pair<EntityId,uint64_t>> seen;auto n=count(a,0,4096);for(uint32_t i=0;i<n;++i){ScriptStateRecord r;a(r.entity,r.slot,r.json);const auto* d=w.RuntimeDefinition(r.entity);a.Require(d&&std::any_of(d->scripts.begin(),d->scripts.end(),[&](const auto& s){return s.id==r.slot&&s.enabled;})&&seen.emplace(r.entity,r.slot).second,"saved script slot unavailable/duplicate");scripts.push_back(std::move(r));}for(const auto& o:w.ScriptObjects())if(!w.IsTransientEntity(o.id))for(const auto& slot:o.scripts)if(slot.enabled)a.Require(seen.count({o.id,slot.id}),"required restored script slot missing: entity "+std::to_string(o.id)+" slot "+std::to_string(slot.id));a.Require(w.RestoreScriptState(scripts,error,true),"saved script state invalid");}a.Finish();}if(auto it=chunks.find("view-projection");it!=chunks.end()){if((it->second.version!=1&&it->second.version!=2)||!w.view)throw std::runtime_error("invalid view-projection participant");SaveArchive v(it->second.data);float nearPlane=0,farPlane=0;CameraLens lens;v(nearPlane,farPlane);if(it->second.version>=2)v(lens);v.Require(w.SetRuntimeView(w.view->pose,w.view->fov,nearPlane,farPlane,lens),"invalid saved projection");v.Finish();}return true;}catch(const std::exception& e){error=e.what();return false;}}
void WorldPersistence::Published(RuntimeWorld& w){w.m_restoreConstruction=false;
 // Wheels restore before deformable participants create their physical carriers.
 // Publish derived presentation only after every restored body is available,
 // including a paused cold load that will not run a physics step yet.
 w.PublishWheels();for(auto id:w.m_wheelOwners)if(auto* wheel=w.RuntimeWheel(id))wheel->previous=wheel->state;
 w.ResetAudioMotion();
 w.m_touchEntityHistory.clear();
 w.m_touchArticulationHistory.clear();
 for(const auto& o:w.ScriptObjects()) {
     auto b=w.RuntimeBody(o.id);
     if(b.IsValid())w.m_touchEntityHistory[b.id]=o.id;
 }
 // A restored limb may leave the rig before the first post-load dispatch.
 // Exit callbacks still belong to the saved pair. Bind the joint names to
 // the reconstructed handles while the restored articulation is intact.
 for(const auto& [owner,rig]:w.m_ragdolls) {
     for(const auto& limb:rig.bodies) {
         w.m_touchEntityHistory[limb.body.id]=limb.entity;
         w.m_touchArticulationHistory[limb.body.id]={owner,SkeletonJointKey(rig.asset->skeleton,limb.node)};
     }
 }
}

bool WorldPersistence::PrepareAudio(RuntimeWorld& w,std::string& error){
 for(auto& source:w.m_audioEmitters){auto it=w.m_audioResume.find(source.id);if(it==w.m_audioResume.end()||!source.settings.enabled)continue;
  if(!w.m_audioSystem||!w.m_assets){error="saved audio service unavailable";return false;}auto& saved=it->second;
  if(!source.voice.IsValid()){
   if(source.settings.loading==AudioLoading::Streamed){auto path=w.m_assets->GetStreamAudioPath(source.settings.asset,error);if(!path.empty())source.voice=w.m_audioSystem->CreateStreamVoice(path,source.settings,error);}
   else{auto clip=w.m_assets->GetAudio(source.settings.asset,error);if(clip.IsValid())source.voice=w.m_audioSystem->CreateVoice(clip,source.settings,error);}
   if(!source.voice.IsValid()){if(error.empty())error="loading";return false;}
  }
  if(!saved.seekSubmitted){if(!w.m_audioSystem->Seek(source.voice,saved.time)){error="saved audio cursor cannot be sought";return false;}saved.seekSubmitted=true;}
  AudioVoiceSnapshot voice;if(!w.m_audioSystem->Snapshot(source.voice,voice)){error="saved audio voice lost";return false;}
  if(!voice.error.empty()){error=voice.error;return false;}if(!voice.ready||voice.seeking){error="loading";return false;}if(voice.durationKnown&&saved.time>voice.durationSeconds+1e-4){error="saved audio cursor beyond source duration";return false;}
 }
 return true;
}

// Explicit project exclusions are limited to ephemeral presentation/simple bodies.
// Required subsystem state cannot disappear behind an exclusion flag.
bool RuntimeWorld::SetTransientEntity(EntityId id,bool transient,std::string& error){
 auto* e=FindEntity(id);const auto* d=RuntimeDefinition(id);if(!e||!d){error="stale entity";return false;}
 if(d->particleEmitter&&d->particleEmitter->impacts==ParticleImpactDelivery::Reliable){error="entity "+std::to_string(id)+": reliable particle observations require a persistent owner";return false;}
 if(m_wheelParticipants.count(id)||m_powertrainParticipants.count(id)||d->socket||d->deformable||d->characterMotor||d->wheel||d->powertrain||d->animation||d->ragdoll||d->joint||d->navigationAgent||d->navigationSurface||d->navigationObstacle||d->navigationLink||d->audioEmitter||d->audioListener||d->gravity||d->weather||!d->scripts.empty()){error="entity "+std::to_string(id)+": required component cannot be transient";return false;}
 e->transient=transient;return true;
}

void WorldPersistence::Deformables(RuntimeWorld& w,SaveArchive& a){auto n=count(a,w.m_deformableOwners.size());a.Require(n==w.m_deformableOwners.size(),"deformable participant count differs");std::set<EntityId> seen;for(uint32_t i=0;i<n;++i){EntityId id=0;if(!a.reading){auto it=w.m_deformableOwners.begin();std::advance(it,i);id=*it;}a(id);a.Require(seen.insert(id).second&&w.m_deformableOwners.count(id),"unknown/duplicate saved deformable");std::string error;auto* sim=w.RuntimeDeformable(id,error);a.Require(sim!=nullptr,"required deformable resource not ready: "+error);sim->Persist(a);if(sim->asset->fracture&&sim->asset->fracture->rigid)w.PersistRigidFracture(id,a);for(size_t j=0;j<sim->settings.attachments.size();++j){const auto& attachment=sim->settings.attachments[j];if(attachment.enabled&&!sim->released[j]&&attachment.target)a.Require(w.RuntimeDefinition(attachment.target)&&!w.IsTransientEntity(attachment.target),"required attachment target missing/transient");}if(a.reading){auto& record=w.m_deformables.at(id);record.targets.resize(sim->settings.attachments.size());for(auto& target:record.targets)target.valid=false;++record.revision;}}}
