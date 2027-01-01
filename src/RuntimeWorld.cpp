#include "CompoundPrimitive.h"
#include "NetworkSession.h"
#include "PlanetTiles.h"
#include "terrain/TerrainComponent.h"
#include "terrain/TerrainAsset.h"
#include "terrain/TerrainBudget.h"
#include "terrain/TerrainNavigation.h"
#include "terrain/TerrainPreparation.h"
#include "PowertrainAuthoring.h"
#include "SceneSession.h"
#include "PerformanceProfiler.h"
#include "RuntimeWorld.h"
#include "planet/PlanetResidency.h"
#include "planet/PlanetGeography.h"
#include "render/StaticVisibility.h"
#include "PlanarAuthoring.h"
#include <glm/gtc/matrix_transform.hpp>
#include "CollisionAuthoring.h"
#include <fstream>
#include <sstream>
#include "Prefab.h"
#include <set>
#include <sstream>
#include "SceneSerialization.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include <glm/gtc/quaternion.hpp>

#include "BoxVolume.h"
#include "FaithfulGravity.h"
#include "RadialTerrain.h"
#include "fluid/GameWaterRuntime.h"
#include "RadicalGravity.h"
#include "OrientedGravityVolume.h"
#include "ResourceManager.h"
#include "PhysicalMaterial.h"
#include "SceneFingerprint.h"
#include "SphericalVolume.h"
#include "UniformGravity.h"

namespace {
constexpr float kFaithfulMagnitude = 9.81f;
// Below these an entity leaving Full simulation is treated as resting on
// whatever supported it (CoarseMotion::Settled) rather than in free flight.
constexpr float kSettledLinearSpeed = 0.05f;
constexpr float kSettledAngularSpeed = 0.05f;

// m_regionAssets identifies the owner's entries in the world teardown list.
// A dormant body may have a material ID without ever having acquired its pin.
// Never take a release from another body that happens to share that ID.
void UpdatePhysicalMaterialPin(ResourceManager* resources, std::vector<AssetId>& worldRefs,
                               std::map<EntityId,std::vector<AssetId>>& owners, EntityId id,
                               const AssetId& previous, const AssetId& next) {
    if (!resources || (previous.empty() && next.empty())) return;
    auto& refs=owners[id];
    if (!previous.empty()) {
        const auto held=std::find(refs.begin(),refs.end(),previous);
        if (held!=refs.end()) {
            if (previous==next) return;
            const auto entry=std::find(worldRefs.begin(),worldRefs.end(),previous);
            if (entry!=worldRefs.end()) {
                worldRefs.erase(entry);
                resources->ReleaseRef(previous);
            }
            refs.erase(held);
        }
    }
    if (!next.empty()) {
        resources->AddRef(next);
        worldRefs.push_back(next);
        refs.push_back(next);
    }
    if (refs.empty()) owners.erase(id);
}

EntityPhysicalState StateFromDefinition(const SceneObject& o) {
    EntityPhysicalState state;
    state.position = o.transform.position;
    state.rotation = glm::normalize(o.transform.rotation);
    if (o.body) {state.linearVelocity = o.body->initialLinearVelocity;state.angularVelocity=o.body->initialAngularVelocity;}
    return state;
}

// A private restore can prepare terrain while the appearance catalog is read.
// One lane walks the bounded owner set. No world, renderer or body handles
// cross this boundary. Leave failures to the ordinary ordered creation path.
using RestoredTerrain = std::map<SceneObjectId, TerrainV2::PreparedAsset>;
void PrepareRestoreTerrain(const Scene& scene, const AssetDatabase& assets,
                           const ProjectNavigation& config, RestoredTerrain& result) {
    JUDAS_PROFILE_SCOPE("Restore terrain preparation");
    for (const auto& o : scene.Objects()) {
        if (!o.landscape || o.landscape->planet) continue;
        std::string error;
        if (!TerrainV2::ValidateOwner(o, &assets, error)) return;
        const auto* asset = assets.Find(o.landscape->asset);
        std::optional<TerrainV2::NavigationInput> nav;
        if (o.navigationSurface && o.navigationSurface->enabled) {
            nav.emplace();
            nav->settings = *o.navigationSurface;
            nav->profile = config.profiles.at(nav->settings.profile);
        }
        TerrainV2::PreparedAsset prepared;
        if (!TerrainV2::PrepareAsset(asset->path, asset->id, prepared, error, {}, nav ? &*nav : nullptr))
            return;
        result.emplace(o.id, std::move(prepared));
    }
}

// The appearance catalog also covers resources that gameplay can assign
// later. Hash each file afresh, then publish in asset-ID order exactly as
// the save fingerprint requires. Workers never touch the world or its UI.
bool FingerprintAppearance(const AssetDatabase& assets, JobSystem* jobs,
                           const std::function<void()>& yield, std::string& fingerprint,
                           std::string& error) {
    JUDAS_PROFILE_SCOPE("Appearance source digests");
    struct Source {
        const AssetRecord& asset;
        std::string digest;
        void Read() {
            if (asset.missing) return;
            std::string detail;
            if (!SceneFingerprintSha256File(asset.path, digest, detail)) digest.clear();
        }
    };
    std::string content = "Judas.MaterialSources.1";
    auto append = [&](const Source& source) {
        if (source.digest.empty()) {
            error = (source.asset.missing ? "missing appearance asset " : "cannot read appearance asset ")
                    + source.asset.relativePath;
            return false;
        }
        content += source.asset.id;
        content += source.digest;
        return true;
    };

    std::vector<Source> pending;
    for (const auto& entry : assets.Records()) {
        if (yield) yield();
        const auto& asset = entry.second;
        if (asset.type != AssetType::Material && asset.type != AssetType::Environment &&
            asset.type != AssetType::Texture && asset.type != AssetType::Mesh) continue;
        if (!jobs || yield) {
            // Keep progress callbacks interleaved with the same reads.
            Source source{asset, {}};
            source.Read();
            if (!append(source)) return false;
        } else {
            pending.push_back({asset, {}});
            if (asset.missing) break;
        }
    }
    if (!pending.empty()) {
        const unsigned lanes = std::min(4u, jobs->WorkerCount() + 1);
        jobs->ParallelFor(pending.size(), 1, lanes,
            [&](std::size_t i) { pending[i].Read(); }, "Hash appearance files");
        for (const auto& source : pending)
            if (!append(source)) return false;
    }
    fingerprint = SceneFingerprintSha256(fingerprint + content);
    return true;
}
}  // namespace

RuntimeWorld::RuntimeWorld() = default;

RuntimeWorld::~RuntimeWorld() {
    Destroy();
}

bool RuntimeWorld::EntityRequiresFull(const SceneObject& o) {
    if (o.combustible || o.characterMotor || o.wheel || o.powertrain || o.deformable || !o.scripts.empty()) return true;
    if (o.body && (o.body->shape == SceneShape::Compound||o.body->shape==SceneShape::Planar)) return true;
    if (o.body && o.body->motion != SceneBodyMotion::Dynamic) return true;
    return false;
}

bool RuntimeWorld::ValidateVisualAssets(const SceneObject& o, std::string& error) const {
    if(!TerrainV2::ValidateOwner(o,m_assets?m_assets->Assets():nullptr,error))return false;
    if(!ValidatePlanarDefinition(o,error))return false;
    const bool planar=o.body&&o.body->shape==SceneShape::Planar;
    if(planar||m_hasPlanarPhysics){
        for(const auto& [id,existing]:m_scriptDefinitions){if(id==o.id||!RuntimeBody(id).IsValid())continue;
            if((planar&&HasSpatialMotionProducer(existing))||
               (HasSpatialMotionProducer(o)&&existing.body&&existing.body->shape==SceneShape::Planar)){
                error="Mixed 2D/3D physical coupling is unsupported in one runtime world";return false;
            }
        }
    }
    if(o.render&&o.render->shape==SceneShape::Sprite) {
        if(o.render->spritePlayback){
            if(!ValidSpritePlayback(*o.render->spritePlayback)||!m_assets){error="invalid sprite animation or unavailable resources";return false;}
            const auto* record=m_assets->Assets()->Find(o.render->spritePlayback->sheet);
            SpriteSheet sheet;auto sample=o.render->sprite;
            if(!record||record->missing||record->type!=AssetType::SpriteSheet){error="missing/wrong-type sprite sheet";return false;}
            if(!LoadSpriteSheet(record->path,sheet,error)||!SampleSpriteFrame(sheet,*o.render->spritePlayback,sample,error))return false;
            const auto* image=m_assets->Assets()->Find(sheet.texture);
            if(!image||image->missing||image->type!=AssetType::Texture){error="missing/wrong-type sprite sheet texture";return false;}
        }
        if(!ValidSprite(o.render->sprite)){error="invalid sprite dimensions, pivot, image rectangle or sorting";return false;}
        if(m_assets&&!o.render->textureAsset.empty()) {
            const auto* db=m_assets->Assets();const auto* record=db?db->Find(o.render->textureAsset):nullptr;
            if(!record||record->type!=AssetType::Texture){error="sprite image requires a tracked texture asset";return false;}
        }
        return true;
    }
    if(o.deformable){const auto* db=m_assets?m_assets->Assets():nullptr;auto* record=db?db->Find(o.deformable->asset):nullptr;if(!record||record->missing||record->type!=AssetType::Deformable){error="missing/wrong-type deformable asset";return false;}}

    if (!o.render || o.render->shape != SceneShape::Mesh || !m_assets) return true;
    const AssetDatabase* db = m_assets->Assets();
    const auto check = [&](const AssetId& id, AssetType type) {
        if (id.empty()) return true;
        const AssetRecord* record = db ? db->Find(id) : nullptr;
        if (!record) {
            error = "unknown asset id " + id;
            return false;
        }
        if (record->type != type) {
            error = "asset " + record->relativePath + " is a " + AssetTypeName(record->type) + ", not a " + AssetTypeName(type);
            return false;
        }
        return true;
    };
    if (o.render->meshAsset.empty()) {
        error = "mesh render has no mesh asset";
        return false;
    }
    if (!check(o.render->meshAsset, AssetType::Mesh) ||
        !check(o.render->shadowMeshAsset, AssetType::Mesh) || !check(o.render->textureAsset, AssetType::Texture)) return false;
    return true;
}

bool RuntimeWorld::RequestVisualAssets(const SceneObject& o, std::string* outError) {
    std::string error;
    if (!ValidateVisualAssets(o, error)) { if (outError) *outError = error; return false; }
    if(o.render&&o.render->shape==SceneShape::Sprite&&m_assets&&!o.render->textureAsset.empty()) {
        m_assets->AddRef(o.render->textureAsset);m_referencedAssets.push_back(o.render->textureAsset);
        m_assets->RequestTexture(o.render->textureAsset,JobPriority::High);
    }
    if(o.render&&o.render->spritePlayback&&m_assets){
        const auto& id=o.render->spritePlayback->sheet;const auto* record=m_assets->Assets()->Find(id);SpriteSheet sheet;
        if(!record||!LoadSpriteSheet(record->path,sheet,error)){if(outError)*outError=error;return false;}
        for(const auto& ref:{id,sheet.texture}){m_assets->AddRef(ref);m_referencedAssets.push_back(ref);}
        m_assets->GetSpriteSheet(id,error);m_assets->RequestTexture(sheet.texture,JobPriority::High);
    }
    if(o.render&&m_assets)for(const auto& slot:o.render->materials)if(!slot.asset.empty()){m_assets->AddRef(slot.asset);m_referencedAssets.push_back(slot.asset);m_assets->RequestMaterial(slot.asset,JobPriority::High);}
    if (!o.render || o.render->shape != SceneShape::Mesh || !m_assets) return true;
    // Demand: referenced for the life of this world; the load runs in the
    // background and presentation picks it up when Ready.
    const auto& proxy = o.render->shadowMeshAsset;
    if (!proxy.empty() && proxy != o.render->meshAsset && !m_assets->StreamableVisual(proxy)) {
        m_assets->AddRef(proxy);
        m_referencedAssets.push_back(proxy);
        m_assets->RequestMesh(proxy, JobPriority::Normal);
    }
    // Cold world restoration needs every animation owner, including rigs
    // used only by an inventory preview on graphical clients.
    const bool rig = o.animation && (o.ragdoll || !m_assets->GetRenderer());
    if(rig || !m_assets->StreamableVisual(o.render->meshAsset)){
        m_assets->AddRef(o.render->meshAsset);
        m_referencedAssets.push_back(o.render->meshAsset);
        if (rig) m_assets->RequestRig(o.render->meshAsset, JobPriority::High);
        else m_assets->RequestMesh(o.render->meshAsset, JobPriority::High);
    }
    if (!o.render->textureAsset.empty()&&!m_assets->StreamableVisual(o.render->textureAsset)) {
        m_assets->AddRef(o.render->textureAsset);
        m_referencedAssets.push_back(o.render->textureAsset);
        m_assets->RequestTexture(o.render->textureAsset, JobPriority::High);
    }
    return true;
}

bool RuntimeWorld::InstantiateEntityBody(EntityRecord& record, const EntityPhysicalState& state,
                                         std::string* outError) {
    const SceneObject& o = record.definition;
    const SceneBodyComponent& b = *o.body;
    if(b.shape==SceneShape::Planar){
        auto initial=record.definition;initial.transform.position=state.position;initial.transform.rotation=state.rotation;
        initial.body->initialLinearVelocity=state.linearVelocity;initial.body->initialAngularVelocity=state.angularVelocity;
        std::string error;if(!ValidatePlanarDefinition(initial,error)){if(outError)*outError=error;return false;}
    }
    BodyHandle handle;
    try {
    switch (b.shape) {
        case SceneShape::Box:
            handle = m_physics.CreateDynamicBox(state.position, b.halfExtents, b.mass, b.friction, b.restitution);
            break;
        case SceneShape::Sphere:
            handle = m_physics.CreateDynamicSphere(state.position, b.radius, b.mass, b.friction, b.restitution);
            break;
        case SceneShape::Capsule:
        case SceneShape::Cylinder:
        case SceneShape::Planar:
        case SceneShape::ConvexHull: {
            Shape shape;std::string error;if(!ResolveBodyCollision(b,m_assets,shape,error)){if(outError)*outError=error;return false;}
            handle=m_physics.CreateShape(shape,{state.position,state.rotation},true,b.mass,b.friction,b.restitution);break;
        }
        case SceneShape::TriangleMesh:break;
        case SceneShape::Compound:
            if(ExtendedCompound(b)){Shape shape;std::string error;if(!ResolveBodyCollision(b,m_assets,shape,error)){if(outError)*outError=error;return false;}handle=m_physics.CreateShape(shape,{state.position,state.rotation},true,b.mass,b.friction,b.restitution);break;}
            handle = m_physics.CreateDynamicCompoundBoxes(state.position, b.compoundBoxes, b.mass, b.friction,
                                                          b.restitution);
            break;
        case SceneShape::Mesh:
        case SceneShape::Sprite:
            break;
    }
    }catch(const std::exception& e){if(outError)*outError=e.what();return false;}
    if (!handle.IsValid()) {
        if (outError) *outError = "the body could not be created";
        return false;
    }
    if(b.shape==SceneShape::Planar)m_hasPlanarPhysics=true;
    // Reconstruction hands the body its retained pose AND velocities: no
    // reset to rest, no impulse.
    if(!b.physicalMaterial.empty()){if(!m_assets){m_physics.DestroyBody(handle);if(outError)*outError="physical material requires project resources";return false;}std::string error;auto mat=m_assets->RequirePhysicalMaterial(b.physicalMaterial,error);if(!mat){m_physics.DestroyBody(handle);if(outError)*outError=error;return false;}m_physics.SetPhysicalMaterial(handle,b.physicalMaterial,b.physicalMaterialOverride?b.friction:mat->friction,b.physicalMaterialOverride?b.restitution:mat->restitution);}
    m_physics.SetCollisionFilter(handle,b.collisionLayer,b.collisionMask);
    m_physics.SetBodySensor(handle,b.sensor);m_physics.SetBodyEnabled(handle,b.enabled);
    m_physics.SetBodyTags(handle,TagsOf(record.id));
    m_entityCategories[record.id].body=handle;
    m_physics.ResetBody(handle, state.position, state.rotation);
    m_physics.SetLinearVelocity(handle, state.linearVelocity);
    m_physics.SetAngularVelocity(handle, state.angularVelocity);
    if(b.motion!=SceneBodyMotion::Dynamic){
        const auto motion=b.motion==SceneBodyMotion::Kinematic?BodyMotionType::Kinematic:BodyMotionType::Static;
        if(!m_physics.SetMotionType(handle,motion,b.mass,false)){
            m_physics.DestroyBody(handle);if(outError)*outError="unsupported prescribed body authority";return false;
        }
        if(motion==BodyMotionType::Kinematic&&b.enabled&&(state.linearVelocity!=glm::vec3(0)||state.angularVelocity!=glm::vec3(0))&&
           !m_physics.SetKinematicVelocity(handle,state.linearVelocity,state.angularVelocity)){
            m_physics.DestroyBody(handle);if(outError)*outError="unusable initial prescribed velocity";return false;
        }
    }
    // Pin on the first successful instantiation, including a managed wake.
    // Subsequent body reconstructions reuse that owner's existing reference.
    UpdatePhysicalMaterialPin(m_assets,m_referencedAssets,m_regionAssets,record.id,
                              b.physicalMaterial,b.physicalMaterial);
    DynamicBody& slot = m_dynamicBodies[record.slot];
    slot.Rebind(handle);
    slot.SetPoseFromState(state.position, state.rotation);
    slot.SnapPresentation();
    return true;
}

bool RuntimeWorld::SetBodyMaterial(EntityId id,const std::string& asset,const PhysicalMaterial* factors,
                                   std::string& error) {
    const auto* d=RuntimeDefinition(id);
    const auto body=RuntimeBody(id);
    if (!d || !d->body || !body.IsValid()) {error="stale entity or unavailable physical body";return false;}
    PhysicalMaterial material{d->body->friction,d->body->restitution};
    if (!asset.empty()) {
        if (!m_assets) {error="physical material needs project resources";return false;}
        auto loaded=m_assets->RequirePhysicalMaterial(asset,error);
        if (!loaded) return false;
        material=*loaded;
    }
    if (factors) material=*factors;
    if (!ValidPhysicalMaterial(material,error)) return false;
    if (!m_physics.SetPhysicalMaterial(body,asset,material.friction,material.restitution)) {
        error="physical material mutation failed";
        return false;
    }
    auto settings=*d->body;
    settings.physicalMaterial=asset;
    settings.physicalMaterialOverride=factors!=nullptr;
    settings.friction=material.friction;
    settings.restitution=material.restitution;
    UpdatePhysicalMaterialPin(m_assets,m_referencedAssets,m_regionAssets,id,
                              d->body->physicalMaterial,settings.physicalMaterial);
    m_scriptDefinitions.at(id).body=settings;
    if (auto* e=FindEntity(id)) e->definition.body=settings;
    if (m_runtimeTerrain && m_runtimeTerrain->IsLandscape(id)) m_runtimeTerrain->Synchronize();
    return true;
}

void RuntimeWorld::ReleaseEntityBody(EntityRecord& record) {
    DynamicBody& slot = m_dynamicBodies[record.slot];
    if (slot.IsLive()) {
        m_physics.DestroyBody(slot.Handle());
        slot.Rebind(BodyHandle{});
    }
}

bool RuntimeWorld::AppendEntitySlot(const SceneObject& o, bool authored, const EntityPhysicalState& state,
                                    SimulationFidelity fidelity, std::string* outError) {
    const SceneBodyComponent& b = *o.body;
    DynamicBody::Visual visual;
    visual.shape = b.shape == SceneShape::Sphere ? DynamicBody::Shape::Sphere : DynamicBody::Shape::Box;
    visual.halfExtents = b.halfExtents;
    visual.radius = b.radius;
    if (o.render) visual.color = o.render->color;

    DynamicVisual dv;
    dv.id = o.id;
    dv.name = o.name;
    dv.hasRender = o.render.has_value();
    if (o.render) dv.render = *o.render;
    dv.compoundBoxes = b.compoundBoxes;
    dv.scale = o.transform.scale;
    dv.initialLinearVelocity = b.initialLinearVelocity;

    if (!RequestVisualAssets(o, outError)) return false;

    EntityRecord record;
    record.id = o.id;
    record.name = o.name;
    record.definition = o;
    record.authored = authored;
    record.managed = b.managed;
    record.requiresFull = EntityRequiresFull(o);
    record.state = state;
    record.slot = m_dynamicBodies.size();
    if (record.requiresFull||m_jointParticipants.count(o.id)||m_wheelParticipants.count(o.id)||m_powertrainParticipants.count(o.id)) fidelity = SimulationFidelity::Full;
    record.fidelity = fidelity;
    record.lifecycle = fidelity == SimulationFidelity::Dormant ? EntityLifecycle::Unloaded : EntityLifecycle::Active;
    if (fidelity == SimulationFidelity::Dormant) record.dormantSinceSeconds = m_simulationTime;
    record.coarseMotion = glm::length(state.linearVelocity) < kSettledLinearSpeed &&
                                  glm::length(state.angularVelocity) < kSettledAngularSpeed
                              ? CoarseMotion::Settled
                              : CoarseMotion::Inertial;

    m_dynamicBodies.emplace_back(BodyHandle{}, visual, o.transform.position, glm::normalize(o.transform.rotation));
    m_dynamicBodies.back().SetPoseFromState(state.position, state.rotation);
    m_dynamicBodies.back().SnapPresentation();
    m_dynamicVisuals.push_back(dv);
    m_entities.push_back(record);
    if (fidelity == SimulationFidelity::Full) {
        if (!InstantiateEntityBody(m_entities.back(), state, outError)) {
            m_dynamicBodies.pop_back();
            m_dynamicVisuals.pop_back();
            m_entities.pop_back();
            return false;
        }
    }
    ++m_entityVersion;
    return true;
}

bool RuntimeWorld::Build(const Scene& authored, ResourceManager* resources, std::string& outError, const ProjectClassification* categories,const ProjectNavigation* navigation,bool runtimeSnapshot) {
    if(!ValidateAppearance(authored.Settings(),outError))return false;
 JUDAS_PROFILE_SCOPE("World build"); PerformanceProfiler::Get().Boundary("World build");
    if(m_preparationYield)m_preparationYield();
    Scene resolved, scene;
    if(runtimeSnapshot){resolved=scene=authored;} // already resolved world-space definitions, source content validated by save service
    else if (!ResolvePrefabs(authored, resources ? resources->Assets() : nullptr, resolved, outError) ||
        !FlattenHierarchy(resolved, scene, outError)) return false;
    if(!runtimeSnapshot && !PlanetGeography::ValidateOwners(scene,outError))return false;
    bool hasPlanar=false;if(!ValidatePlanarScene(scene,hasPlanar,outError))return false;
    const ProjectClassification selected=categories?*categories:ProjectClassification{};
    if(!ValidateSceneClassification(scene,selected,outError))return false;
    const auto navConfig=navigation?*navigation:ProjectNavigation{};if(!navConfig.Validate(outError))return false;
    for(const auto& o:scene.Objects()){if(!ValidateNavigationComponents(o,outError))return false;if((o.navigationSurface&&!navConfig.profiles.count(o.navigationSurface->profile))||(o.navigationAgent&&!navConfig.profiles.count(o.navigationAgent->profile))||(o.navigationModifier&&!navConfig.areas.names.count(o.navigationModifier->area))||(o.navigationLink&&!navConfig.areas.names.count(o.navigationLink->area))){outError="unknown navigation profile/area";return false;}if(o.navigationAgent)for(auto [id,c]:o.navigationAgent->costs)if(!navConfig.areas.names.count(id)){outError="unknown navigation area cost";return false;}}
    int activeAudioListeners=0;
    for(const auto& o:scene.Objects())if(o.audioListener&&o.audioListener->enabled)++activeAudioListeners;
    if(activeAudioListeners>1){outError="more than one enabled audio listener";return false;}
    for (const auto& o : scene.Objects()) {
        if (o.renderCamera) {
            const auto& c = *o.renderCamera;
            if (!ValidCameraLens(c.lens) || c.width < 1 || c.width > 4096 || c.height < 1 || c.height > 4096 ||
                c.updateEveryFrames < 1 || !(c.verticalFovDegrees > 0 && c.verticalFovDegrees < 179) ||
                !(c.nearPlane > 0 && c.farPlane > c.nearPlane) ) {
                outError = "invalid render-camera configuration"; return false;
            }
        }
        if (o.render && o.render->textureCamera) {
            const auto* c = scene.Find(o.render->textureCamera);
            if (!c || !c->renderCamera || !o.render->textureAsset.empty() ||
                (o.render->shape != SceneShape::Box && o.render->shape != SceneShape::Sphere && o.render->shape != SceneShape::Mesh)) {
                outError = "invalid render-camera texture reference"; return false;
            }
        }
    }
    std::string fingerprint;
    if (!ComputeSceneFingerprint(scene, fingerprint, outError)) return false;
    if(resources&&resources->Assets()){
        std::set<std::string> collisionIds;for(const auto& o:scene.Objects())if(o.body){if(!o.body->collisionAsset.empty())collisionIds.insert(o.body->collisionAsset);for(auto& c:o.body->compoundBoxes)if(!c.assetId.empty())collisionIds.insert(c.assetId);}
        if(!collisionIds.empty()){std::string content="Judas.CollisionSources.1:"+fingerprint;for(auto& id:collisionIds){auto* a=resources->Assets()->Find(id);std::string hash;if(!a||a->missing||a->type!=AssetType::Collision||!SceneFingerprintSha256File(a->path,hash,outError)){outError="missing collision asset "+id+": "+outError;return false;}content+=id+hash;}fingerprint=SceneFingerprintSha256(content);}
    }
    RestoredTerrain restoredTerrain;
    bool appearanceDependencies=!scene.Settings().roomProbeAsset.empty() ||
        !scene.Settings().secondRoom.roomProbeAsset.empty() || scene.Settings().linearRendering||!scene.Settings().environmentAsset.empty();
    for(const auto& o:scene.Objects())appearanceDependencies|=o.render&&!o.render->materials.empty();
    if(resources&&resources->Assets()){
        // Registered M57 resources may be assigned later by project scripts.
        // Projects without optional M57 content retain their previous baseline.
        for(const auto& [id,record]:resources->Assets()->Records())
            appearanceDependencies|=record.type==AssetType::Material||record.type==AssetType::Environment;
        if (appearanceDependencies) {
            auto* jobs = resources->Jobs();
            const auto& assets = *resources->Assets();
            // Preserve progress callbacks, owner admission and the normal
            // serial path on small pools. Join both tasks before validation.
            bool overlap = false;
            if (runtimeSnapshot && !m_preparationYield && jobs && !jobs->IsShutDown() &&
                jobs->WorkerCount() >= 2) {
                size_t owners = 0;
                for (const auto& o : scene.Objects()) if (o.landscape) {
                    ++owners;
                    overlap |= !o.landscape->planet;
                }
                overlap &= owners <= TerrainV2::MaxActiveOwners;
            }
            if (overlap) {
                bool valid = false;
                jobs->ParallelFor(2, 1, 2, [&](size_t i) {
                    if (i == 0) PrepareRestoreTerrain(scene, assets, navConfig, restoredTerrain);
                    else valid = FingerprintAppearance(assets, jobs, {}, fingerprint, outError);
                }, "Restore source preparation");
                if (!valid) return false;
            } else if (!FingerprintAppearance(assets, jobs, m_preparationYield, fingerprint, outError))
                return false;
        }
    }

    if(std::any_of(scene.Objects().begin(),scene.Objects().end(),[](const auto& o){return !o.scripts.empty();})){
        if(!resources||!resources->Assets()){outError="scripted scene requires a project asset database";return false;}
        std::string scripts;if(!ScriptSystem::SourceFingerprint(*resources->Assets(),scene,scripts,outError,false))return false;
        fingerprint=SceneFingerprintSha256(fingerprint+scripts);
    }
    if(std::any_of(scene.Objects().begin(),scene.Objects().end(),[](const auto& o){return o.ui.has_value()||!o.scripts.empty();})&&resources&&resources->Assets()&&std::any_of(resources->Assets()->Records().begin(),resources->Assets()->Records().end(),[](const auto& p){return p.second.type==AssetType::UI;})){
        if(!resources||!resources->Assets()){outError="UI scene requires project assets";return false;}
        std::string bytes="Judas.UISources.1";
        for(const auto& p:resources->Assets()->Records())if(p.second.type==AssetType::UI){if(m_preparationYield)m_preparationYield();std::ifstream file(p.second.path);std::ostringstream contents;contents<<file.rdbuf();bytes+=p.first+SceneFingerprintSha256(contents.str());}
        fingerprint=SceneFingerprintSha256(fingerprint+SceneFingerprintSha256(bytes));
    }
    {std::string terrainSources;if(!TerrainV2::SourceFingerprint(scene,resources?resources->Assets():nullptr,terrainSources,outError))return false;if(!terrainSources.empty())fingerprint=SceneFingerprintSha256(fingerprint+terrainSources);}
    if(resources&&resources->Assets()){std::string navBytes="Judas.NavSources.1";bool has=false;for(const auto& o:scene.Objects())if(o.navigationSurface){has=true;auto* asset=resources->Assets()->Find(o.navigationSurface->asset);if(asset){std::ifstream file(asset->path,std::ios::binary);std::ostringstream contents;contents<<file.rdbuf();navBytes+=asset->id+SceneFingerprintSha256(contents.str());}}if(has)fingerprint=SceneFingerprintSha256(fingerprint+navBytes);}
    if(resources&&resources->Assets()){bool localized=std::any_of(resources->Assets()->Records().begin(),resources->Assets()->Records().end(),[](const auto& p){return p.second.type==AssetType::Catalog;});if(auto control=SceneControl())localized|=!control->Localization(resources).Configuration().fonts.empty();if(localized){std::string bytes="Judas.LocalizationSources.1";for(auto& p:resources->Assets()->Records())if(p.second.type==AssetType::Catalog||p.second.type==AssetType::Font){std::ifstream f(p.second.path,std::ios::binary);if(!f){outError="cannot fingerprint localization dependency "+p.first;return false;}std::string content(std::istreambuf_iterator<char>(f),{});bytes+=p.first+SceneFingerprintSha256(content);}if(auto control=SceneControl())bytes+=control->Localization(resources).Configuration().Encode();fingerprint=SceneFingerprintSha256(fingerprint+bytes);}}
    Destroy();
    m_restoreConstruction=runtimeSnapshot;
    m_categories=selected;
    m_navigation=std::make_unique<NavigationSystem>(navigation?*navigation:ProjectNavigation{});
    m_assets = resources;
    m_audioSystem=resources?resources->GetAudioSystem():nullptr;
    m_settings = scene.Settings();
    m_hasPlanarPhysics=hasPlanar;
    // Fresh save restoration retains the authored reset dependency as well as the selected environment.
    if(m_assets&&!m_settings.appearanceResetState.empty()){
        SceneSettings baseline;std::string error;
        if(!DecodeAppearanceState(m_settings.appearanceResetState,baseline,error)){outError=error;Destroy();return false;}
        if(!baseline.environmentAsset.empty()&&baseline.environmentAsset!=m_settings.environmentAsset){
            m_assets->AddRef(baseline.environmentAsset);m_referencedAssets.push_back(baseline.environmentAsset);m_assets->RequestEnvironment(baseline.environmentAsset,JobPriority::High);
        }
    }
    if (m_assets) {
        for (const auto* id : {&m_settings.roomProbeAsset, &m_settings.secondRoom.roomProbeAsset}) {
            if (id->empty()) continue;
            m_assets->AddRef(*id);
            m_referencedAssets.push_back(*id);
            m_assets->RequestEnvironment(*id,JobPriority::High);
        }
    }
    if(m_assets&&!m_settings.environmentAsset.empty()){m_assets->AddRef(m_settings.environmentAsset);m_referencedAssets.push_back(m_settings.environmentAsset);m_assets->RequestEnvironment(m_settings.environmentAsset,JobPriority::High);}
    if(std::any_of(resolved.Objects().begin(),resolved.Objects().end(),[](const auto& o){return o.parent!=0;})){
        m_hierarchy=resolved;
        if(runtimeSnapshot)for(auto& local:m_hierarchy.Objects())if(local.parent){
            const auto* parent=resolved.Find(local.parent);
            if(!parent){outError="snapshot hierarchy parent unavailable";return false;}
            auto inverse=glm::inverse(parent->transform.rotation);
            if(glm::any(glm::lessThan(glm::abs(parent->transform.scale),glm::vec3(1e-6f)))){outError="snapshot hierarchy singular scale";return false;}
            local.transform.position=(inverse*(local.transform.position-parent->transform.position))/parent->transform.scale;
            local.transform.rotation=glm::normalize(inverse*local.transform.rotation);
            local.transform.scale/=parent->transform.scale;
        }
    }
    if (!m_physics.Init()) {
        outError = "physics initialization failed";
        return false;
    }
    m_physics.SetJobSystem(resources ? resources->Jobs() : nullptr);
    m_built = true;
    for(const auto& o:scene.Objects())if(o.wheel)m_wheelParticipants.insert(o.wheel->chassis);
    for(const auto& o:scene.Objects())if(o.powertrain)for(auto id:PowertrainReferences(*o.powertrain))m_powertrainParticipants.insert(id);
    for(const auto& o:scene.Objects())if(o.joint){m_jointParticipants.insert(o.joint->bodyA);if(o.joint->bodyB)m_jointParticipants.insert(o.joint->bodyB);}

    if (m_settings.fidelityPolicy == SceneFidelityPolicy::Distance) {
        m_policy = std::make_unique<DistanceFidelityPolicy>(m_settings.fidelityFullRadius,
                                                            m_settings.fidelityCoarseRadius);
    }
    // The policy's focus at load: the player start. A managed entity that
    // the policy would not simulate fully is never given a live body at
    // all — a large world does not wake everything up just to put most of
    // it back to sleep.
    FidelityPolicyContext loadContext;

    auto restoredPolicy=runtimeSnapshot?std::move(m_policy):std::unique_ptr<FidelityPolicy>{};
    if (!AppendSceneObjects(scene, true, loadContext, outError, nullptr, &restoredTerrain)) { Destroy(); return false; }
    if(runtimeSnapshot)m_policy=std::move(restoredPolicy);
    SynchronizeJoints();
    for(const auto& o:scene.Objects())if((runtimeSnapshot||m_hasScripts||o.landscape||o.animation||o.ragdoll||o.characterMotor||o.wheel||o.powertrain||o.deformable||o.weather||o.basicWater||(m_advancedFluids&&o.fluidVolume)||(o.particleEmitter&&o.particleEmitter->impacts==ParticleImpactDelivery::Reliable)||!NavigationProperties(o).empty())&&!FindEntity(o.id)){
        std::string unsupported;
        // A validated cold snapshot contains scene-authored global owners too.
        // Runtime-spawn restrictions must not omit their saved state records.
        const bool gridOwner=m_advancedFluids&&o.fluidVolume;
        if(!runtimeSnapshot&&o.scripts.empty()&&!gridOwner&&!o.landscape&&!ValidateEntityDefinition(o,unsupported))continue;
        EntityRecord e;e.id=o.id;e.name=o.name;e.definition=o;e.authored=true;e.requiresFull=true;
        e.state=StateFromDefinition(o);e.slot=std::numeric_limits<std::size_t>::max();m_extraEntities.push_back(e);
    }
    if(!BuildGridWater(scene,outError)){Destroy();return false;}
    m_composed=m_sceneControl&&m_sceneControl->ComposedProject();
    m_baselineFingerprint = SceneFingerprintSha256("Judas.ScriptedRuntime.1:" + fingerprint);
    return true;
}

bool RuntimeWorld::AppendSceneObjects(const Scene& scene, bool authored,
    const FidelityPolicyContext& loadContext, std::string& outError, TerrainV2::PreparedAsset* preparedTerrain,
    RestoredTerrain* restored) {
    std::map<std::pair<PowertrainShaftKind,EntityId>,EntityId> claims;
    const auto claim=[&](const SceneObject& object){if(!object.powertrain)return true;for(const auto& shaft:object.powertrain->shafts)if(shaft.kind!=PowertrainShaftKind::Internal){const auto key=std::make_pair(shaft.kind,shaft.target);auto found=claims.find(key);if(found!=claims.end()&&found->second!=object.id){outError="powertrain terminal has competing assembly ownership";return false;}claims[key]=object.id;}return true;};
    // Private staged graphs already own their physical terminals. Public
    // script enumeration deliberately hides them until publication, but must
    // not be used to decide mechanical ownership during construction.
    for(auto owner:m_powertrainOwners){
        const auto definition=m_scriptDefinitions.find(owner);
        const auto* record=FindEntity(owner);
        if(definition!=m_scriptDefinitions.end()&&(!record||record->lifecycle!=EntityLifecycle::Destroyed)&&!claim(definition->second))return false;
    }
    for(const auto& object:scene.Objects())if(!claim(object))return false;
    for(const auto& o:scene.Objects())if(o.wheel){m_wheelOwners.insert(o.id);m_wheelParticipants.insert(o.wheel->chassis);}
    for(const auto& o:scene.Objects())if(o.powertrain){m_powertrainOwners.insert(o.id);for(auto id:PowertrainReferences(*o.powertrain))m_powertrainParticipants.insert(id);}
    for(const auto& o:scene.Objects())if(o.deformable)m_deformableOwners.insert(o.id);
    for(const auto& o:scene.Objects()){if(o.animation)m_animationOwners.insert(o.id);if(o.render&&o.render->spritePlayback)m_spriteAnimationOwners.insert(o.id);}
    for(const auto& o:scene.Objects())if(o.joint){m_jointOwners.insert(o.id);m_jointParticipants.insert(o.joint->bodyA);if(o.joint->bodyB)m_jointParticipants.insert(o.joint->bodyB);}
    const auto fail = [&](const SceneObject& o, const std::string& what) {
        outError = "object " + std::to_string(o.id) + " \"" + o.name + "\": " + what;
        return false;
    };

    // Geographic terrain references do not depend on authored object order.
    // Planet construction creates no collision bodies; ordinary body ordering
    // remains unchanged until explicit physical-interest preparation.
    for(const auto& o:scene.Objects()) {
        if(m_preparationYield)m_preparationYield();
        if(o.planet){std::string e;if(!ValidatePlanetSettings(*o.planet,e))return fail(o,e);
            if(o.body||o.characterMotor||o.deformable||o.ragdoll||o.wheel||o.parent||o.transform.position!=glm::vec3(0)||o.transform.rotation!=glm::quat(1,0,0,0)||o.transform.scale!=glm::vec3(1))return fail(o,"planet uses an absolute descriptor frame; owner must be an unparented identity transform without another physical producer");
            m_planets.emplace(o.id,std::make_unique<PlanetTiles>(*o.planet,&m_physics,0,kAllCategories,o.tags));}
    }
    for (const SceneObject& o : scene.Objects()) {
        if(m_preparationYield)m_preparationYield();
        if(!ValidateCollisionPlacement(o,outError))return fail(o,outError);
        if(o.ui&&o.ui->enabled){std::string uiError;if(!UI().Load(o.ui->asset,o.ui->name,o.id,uiError))return fail(o,uiError);}
        m_hasScripts|=!o.scripts.empty();
        if(o.deformable){if(o.body||o.animation||o.ragdoll||o.characterMotor||o.transform.scale!=glm::vec3(1))return fail(o,"deformable owns node motion; owner cannot have another motion producer or nonunit scale");std::string error;if(!ValidDeformableSettings(*o.deformable,error)||!ValidateVisualAssets(o,error))return fail(o,error);if(m_assets){m_assets->AddRef(o.deformable->asset);m_referencedAssets.push_back(o.deformable->asset);m_assets->RequestDeformable(o.deformable->asset);}}
        if(o.basicWater){
            if(!ValidateBasicWater(*o.basicWater,outError))return fail(o,outError);
            if(o.transform.scale!=glm::vec3(1))return fail(o,"basic water uses explicit extents; scale must be one");
            m_basicWaterOwners.insert(o.id);
        }
        if(o.body&&m_assets){std::vector<std::string> ids;if(!o.body->collisionAsset.empty())ids.push_back(o.body->collisionAsset);for(auto& c:o.body->compoundBoxes)if(!c.assetId.empty())ids.push_back(c.assetId);for(auto& id:ids){m_assets->AddRef(id);m_referencedAssets.push_back(id);m_assets->RequestCollision(id,JobPriority::High);}}
        const bool ownsNavigation=o.navigationSurface||o.navigationAgent||o.navigationObstacle||o.navigationLink;
        if(ownsNavigation)m_navigationOwners.insert(o.id);
        m_hasNavigation|=ownsNavigation||o.navigationModifier.has_value();
        if(o.hairGroom){
            if(!JudasHair::Validate(*o.hairGroom,outError))return fail(o,outError);
            m_hair.try_emplace(o.id);
        }
        m_scriptDefinitions[o.id]=o;
        if(!RegisterWeather(o,outError))return fail(o,outError);
        if(!o.scripts.empty()) {
            m_scriptOwners.insert(o.id);
            if(m_scripts)m_scripts->InvalidateRuntimeSchedule();
        }
        if(o.characterMotor)m_characterOwners.insert(o.id);
        if(o.powertrain){std::string error;if(!ValidatePowertrainSettings(*o.powertrain,error))return fail(o,error);}
        if(o.wheel){std::string error;if(!ValidateWheelSettings(*o.wheel,error))return fail(o,error);if(o.body||o.characterMotor||o.ragdoll||o.deformable||o.socket||o.transform.scale!=glm::vec3(1))return fail(o,"wheel owns visual placement; no other motion producer or non-unit scale is allowed");}
        m_entityCategories[o.id]={o.tags,o.tags,o.renderLayer,false,{}};
        const glm::vec3 position = o.transform.position;
        const glm::quat rotation = glm::normalize(o.transform.rotation);

        // --- Body ---
        BodyHandle bodyHandle;
        std::size_t dynamicIndex = m_dynamicBodies.size();
        bool isDynamic = false;
        if (o.body) {
            const SceneBodyComponent& b = *o.body;
            if (b.motion == SceneBodyMotion::Static) {
                switch (b.shape) {
                    case SceneShape::Box:
                        bodyHandle = m_physics.CreateStaticBox(position, rotation, b.halfExtents, b.friction, b.restitution);
                        break;
                    case SceneShape::Sphere:
                        bodyHandle = m_physics.CreateStaticSphere(position, b.radius, b.friction, b.restitution);
                        break;
                    case SceneShape::Capsule:
                    case SceneShape::Cylinder:
                    case SceneShape::Planar:
                    case SceneShape::Compound:
                    case SceneShape::ConvexHull:
                    case SceneShape::TriangleMesh:{
                        Shape shape;std::string error;if(!ResolveBodyCollision(b,m_assets,shape,error))return fail(o,error);
                        try{bodyHandle=m_physics.CreateShape(shape,{position,rotation},false,0,b.friction,b.restitution);}catch(const std::exception& e){return fail(o,e.what());}break;
                    }
                    case SceneShape::Mesh:
                    case SceneShape::Sprite:
                        return fail(o, "a body cannot use the mesh shape");
                }
                {
                    StaticBody sb;
                    sb.id = o.id;
                    sb.handle = bodyHandle;
                    sb.shape = b.shape;
                    sb.position = position;
                    sb.rotation = rotation;
                    sb.halfExtents = b.halfExtents;
                    sb.radius = b.radius;
                    m_staticBodies.push_back(sb);
                    auto& categories = m_entityCategories.at(o.id);
                    categories.body = bodyHandle;
                    categories.staticPose = true;
                }
            } else {
                if (b.shape == SceneShape::Mesh) return fail(o, "a body cannot use the mesh shape");
                isDynamic = true;
                const EntityPhysicalState state = StateFromDefinition(o);
                SimulationFidelity fidelity = SimulationFidelity::Full;
                if (m_policy && b.managed && !EntityRequiresFull(o)&&!m_jointParticipants.count(o.id)&&!m_wheelParticipants.count(o.id)&&!m_powertrainParticipants.count(o.id)) {
                    FidelityPolicyEntity view;
                    view.id = o.id;
                    view.current = SimulationFidelity::Dormant;  // nothing exists yet
                    view.position = state.position;
                    view.linearVelocity = state.linearVelocity;
                    fidelity = m_policy->Desired(view, loadContext);
                }
                std::string entityError;
                if (!AppendEntitySlot(o, /*authored=*/authored, state, fidelity, &entityError)) return fail(o, entityError);
                bodyHandle = m_dynamicBodies[dynamicIndex].Handle();
            }
        } else if (o.render && (o.render->shape == SceneShape::Compound)) {
            return fail(o, "compound/terrain rendering needs a body");
        }

        if(bodyHandle.IsValid()&&o.body){
            // Dynamic and kinematic bodies already bound their material in
            // InstantiateEntityBody. Static shapes are constructed inline above.
            if (!isDynamic && !o.body->physicalMaterial.empty()) {
                const auto& material=o.body->physicalMaterial;
                std::string error;
                auto mat=m_assets?m_assets->RequirePhysicalMaterial(material,error):nullptr;
                if (!mat) return fail(o,"physical material: "+error);
                UpdatePhysicalMaterialPin(m_assets,m_referencedAssets,m_regionAssets,o.id,{},material);
                m_physics.SetPhysicalMaterial(bodyHandle,material,
                    o.body->physicalMaterialOverride?o.body->friction:mat->friction,
                    o.body->physicalMaterialOverride?o.body->restitution:mat->restitution);
            }
            m_physics.SetCollisionFilter(bodyHandle,o.body->collisionLayer,o.body->collisionMask);
            m_physics.SetBodySensor(bodyHandle,o.body->sensor);m_physics.SetBodyEnabled(bodyHandle,PlanetResidency::CollisionEnabled(m_planets,o,o.body->enabled));
            m_physics.SetBodyTags(bodyHandle,o.tags);m_entityCategories[o.id].body=bodyHandle;
        }
        if(o.landscape){
            if(!authored && !TerrainV2::CanDetachPatch(o,m_assets?m_assets->Assets():nullptr,outError))
                return false;
            auto* prepared = preparedTerrain;
            if (restored) {
                auto it = restored->find(o.id);
                if (it != restored->end()) {
                    const auto* asset = m_assets->Assets()->Find(o.landscape->asset);
                    TerrainV2::AssetPages pages;
                    if (!asset || !pages.Open(asset->path, outError) ||
                        pages.Index().fingerprint != it->second.fingerprint)
                        return fail(o, "terrain source changed during restore");
                    prepared = &it->second;
                }
            }
            const bool ready=prepared?LiveTerrain().InstallPrepared(o.id,*prepared,outError):TerrainV2::BuildAuthored(*this,o,outError);
            if(!ready)return fail(o,outError);
        }
        if(o.navigationSurface && o.navigationSurface->enabled && !o.landscape){
            if(!m_assets || !m_assets->Assets()){return fail(o,"navigation surface needs project assets");}
            auto* asset=m_assets->Assets()->Find(o.navigationSurface->asset);
            if(!asset||asset->missing||asset->type!=AssetType::Navigation)return fail(o,"missing/wrong-type navigation asset");
            m_assets->AddRef(asset->id);m_referencedAssets.push_back(asset->id);m_assets->RequestNavigation(asset->id);
        }
        // --- Renderable without a dynamic body ---
        if (o.render && !isDynamic) {
            StaticRenderable sr;
            sr.id = o.id;
            sr.render = *o.render;
            sr.position = position;
            sr.rotation = rotation;
            sr.scale = o.transform.scale;
            std::string assetError;
            if (!RequestVisualAssets(o, &assetError)) return fail(o, assetError);
            if (o.render->shape == SceneShape::Compound) return fail(o, "compound render needs a dynamic body");
            // Removals change the size. An append can also replace a removed
            // owner in the same tick. Dynamic spawns leave this order alone.
            m_staticVisibility.reset();
            m_staticRenderables.push_back(sr);
        }

        // --- Gravity region ---
        if (o.gravity) {
            const SceneGravityComponent& g = *o.gravity;
            std::unique_ptr<GravityField> field;
            if (g.kind == SceneGravityKind::Radial) {
                field = std::make_unique<RadicalGravity>(position, g.magnitude);
            } else {
                const glm::vec3 acceleration = rotation * glm::vec3(0.0f, -g.magnitude, 0.0f);
                // Constructor selection must preserve the complete authored
                // vector. An angular tolerance would erase small rotations.
                if (acceleration == glm::vec3(0.0f, -kFaithfulMagnitude, 0.0f)) {
                    field = std::make_unique<FaithfulGravity>();
                } else {
                    field = std::make_unique<UniformGravity>(acceleration);
                }
            }
            std::unique_ptr<GravityVolume> volume;
            if (g.regionShape == SceneRegionShape::Sphere) {
                volume = std::make_unique<SphericalVolume>(position, g.regionRadius);
            } else {
                volume = std::make_unique<OrientedGravityVolume>(position, rotation, g.regionHalfExtents);
            }
            m_gravityMap.AddRegion(*field, *volume);
            m_gravityFields.push_back(std::move(field));
            m_gravityVolumes.push_back(std::move(volume));
            m_gravityRegions.push_back(GravityRegion{o.id, g, position, rotation});
        }

        if(o.particleEmitter){
            ParticleEmitter e;e.id=o.id;e.transform=o.transform;e.pool=VisualParticlePool(*o.particleEmitter);
            m_particleEmitters.push_back(std::move(e));
        }
        if(o.audioZone){m_audioZones.push_back({o.id,o.transform,*o.audioZone});if(m_assets&&!o.audioZone->asset.empty()){m_assets->AddRef(o.audioZone->asset);m_referencedAssets.push_back(o.audioZone->asset);std::string error;m_assets->GetAudioEnvironment(o.audioZone->asset,error);}}
        if(o.audioEmitter){
            AudioEmitter emitter;emitter.id=o.id;emitter.transform=o.transform;emitter.settings=*o.audioEmitter;
            emitter.wantPlay=emitter.settings.playOnStart;
            if(!isDynamic)emitter.staticBody=bodyHandle;
            m_audioEmitters.push_back(emitter);
            if(m_assets&&!emitter.settings.asset.empty()){
                m_assets->AddRef(emitter.settings.asset);m_referencedAssets.push_back(emitter.settings.asset);
                if(emitter.settings.enabled&&emitter.settings.loading==AudioLoading::Buffered)m_assets->RequestAudio(emitter.settings.asset);
            }
        }
        if(o.audioListener&&o.audioListener->enabled){
            AudioListener listener;listener.id=o.id;listener.transform=o.transform;listener.settings=*o.audioListener;
            if(!isDynamic)listener.staticBody=bodyHandle;
            m_audioListener=listener;
        }
        if (o.renderCamera) {
            RenderCamera camera; camera.id = o.id; camera.transform = o.transform; camera.settings = *o.renderCamera;
            if (!isDynamic) camera.staticBody = bodyHandle;
            m_renderCameras.push_back(camera);
        }
        // --- Standalone light ---
        if (o.light) {
            StaticLight light;
            light.id = o.id;
            light.light = *o.light;
            m_staticLights.push_back(light);
        }

        // --- Celestial ---
        if (o.celestial) {
            if (!o.body) return fail(o, "celestial needs a body");
            if (!isDynamic) {
                if (!(o.celestial->gravitationalParameter > 0.0f)) {
                    return fail(o, "a static celestial source needs a positive gravitational parameter");
                }
                m_pointMassSources.push_back({o.id, o.name, position, o.celestial->gravitationalParameter});
            }
        }

        // --- Atmosphere ---
        if (o.atmosphere) {
            if (m_atmosphere) return fail(o, "M28 supports one atmosphere per scene");
            if (!o.celestial || !(o.celestial->gravitationalParameter > 0.0f)) {
                return fail(o, "atmosphere needs a static celestial gravitational parameter");
            }
            const SceneAtmosphereComponent& a = *o.atmosphere;
            AtmosphereParameters parameters;
            parameters.referenceRadius = a.referenceRadius;
            parameters.topRadius = a.topRadius;
            parameters.gravitationalParameter = o.celestial->gravitationalParameter;
            parameters.polytropicExponent = a.polytropicExponent;
            parameters.referenceDensity = a.referenceDensity;
            parameters.oxidizerMassFraction = a.oxidizerMassFraction;
            parameters.referenceTemperatureKelvin = a.referenceTemperatureKelvin;
            const RadialTerrain* solid = nullptr;

            m_atmosphere.emplace(Atmosphere{o.id, o.name, AtmosphereField(parameters, solid),
                                            ReferenceFrame{position, rotation, glm::vec3(0.0f), glm::vec3(0.0f)},
                                            o.celestial->gravitationalParameter});
        }

        // --- Combustible ---
        if (o.combustible) {
            if (!isDynamic) return fail(o, "combustible needs a dynamic body");
            Combustible c;
            c.id = o.id;
            c.name = o.name;
            c.handle = bodyHandle;
            c.dynamicIndex = dynamicIndex;
            c.sourceRadius = o.body->shape == SceneShape::Sphere ? o.body->radius : o.body->halfExtents.x;
            m_combustibles.push_back(c);
        }


    }

    // Graph registration can refer to bodies that already existed in a
    // reduced representation. Reconstruct them through the same fidelity path
    // used by ordinary simulation; private regional bodies stay unpublished
    // and disabled until their normal publication boundary.
    for(const auto& object:scene.Objects())if(object.powertrain)for(auto target:PowertrainReferences(*object.powertrain)){
        const auto* record=FindEntity(target);
        if(record&&record->definition.body&&record->lifecycle!=EntityLifecycle::Destroyed&&record->fidelity!=SimulationFidelity::Full){
            if(!SetEntityFidelity(target,SimulationFidelity::Full,&outError))return false;
            if(m_regionPending.count(target))m_physics.SetBodyEnabled(m_entityCategories.at(target).body,false);
        }
    }

    for (const Combustible& c : m_combustibles) {
        if (!scene.Find(c.id)) continue;
        const SceneObject* o = scene.Find(c.id);
        const SceneCombustibleComponent& sc = *o->combustible;
        CombustibleMaterial fuel;
        fuel.heatCapacityJPerK = sc.heatCapacityJPerK;
        fuel.initialFuelMassKg = sc.initialFuelMassKg;
        fuel.ignitionTemperatureK = sc.ignitionTemperatureK;
        fuel.maximumFuelRateKgPerSecond = sc.maximumFuelRateKgPerSecond;
        fuel.radiativeAreaSquareMeters = sc.radiativeAreaSquareMeters;
        fuel.retainedCombustionHeatFraction = sc.retainedCombustionHeatFraction;
        float initialTemperature = 300.0f;
        if (m_atmosphere) {
            const AtmosphereSample gas = m_atmosphere->field.Sample(m_physics.GetTransform(c.handle).position,
                                                                    m_atmosphere->frame);
            if (gas.temperatureKelvin > 0.0f) initialTemperature = gas.temperatureKelvin;
        }
        m_combustion.AddBody(c.handle, fuel, initialTemperature);
    }

    RebuildCelestialParticipants();

    for(const auto& o:scene.Objects())ReconcileRenderResources(o.id);
    return true;
}

void RuntimeWorld::RebuildCelestialParticipants() {
    // Only live, explicitly opted-in Full bodies belong to the pair solver.
    // Coarse celestial entities contribute through CoarseSimulation and
    // Simulation's coarse-to-live pass instead.
    m_celestialParticipants.clear();
    for (const EntityRecord& e : m_entities) {
        if (e.lifecycle == EntityLifecycle::Destroyed || !e.definition.celestial) continue;
        if (e.fidelity == SimulationFidelity::Full) {
            const BodyHandle handle = m_dynamicBodies[e.slot].Handle();
            m_celestialParticipants.push_back(handle);
            // Operator forces belong to the entity definition, but their
            // physics handle belongs to this live incarnation. Rebuild both
            // inventories after creation, destruction or fidelity transitions.
        }
    }

    m_celestial = std::make_unique<CelestialGravity>(m_celestialParticipants);
}

void RuntimeWorld::RestoreAuthoredState() {
    if(m_navigation)m_navigation=std::make_unique<NavigationSystem>(m_navigation->Configuration());
    std::vector<EntityId> articulations;for(const auto& entry:m_ragdolls)articulations.push_back(entry.first);
    for(auto id:articulations){std::string error;LeaveRagdoll(id,0,error);}
    // Destroy callbacks may still inspect lazy runtime components. Retire
    // scripts before clearing them so callbacks cannot recreate reset state.
    ReleaseHairGraphics();m_hair.clear();
    m_scripts.reset();m_network.reset();m_players.reset();spawnStates.clear();
    EndWeatherAudio();m_weather.clear();m_weatherResponses.clear();m_weatherShelter={};
    m_ragdollReturns.clear();m_ragdollAutostarted.clear();ClearDeformables();ClearCharacters();m_wheels.clear();m_powertrains.clear();m_spriteAnimationOwners.clear();m_spriteSteps.clear();m_animationInstances.clear();m_physicalAnimations.clear();m_balances.clear();
    m_ui.reset();m_localization.reset();pointerCapture=false;m_touchEntityHistory.clear();m_touchArticulationHistory.clear();m_physics.ClearTouchHistory();
    if (!m_built) return;
    for(const auto& o:ScriptObjects())if(o.ui&&o.ui->enabled){std::string error;UI().Load(o.ui->asset,o.ui->name,o.id,error);}
    for(auto& [id,info]:m_entityCategories){info.tags=info.authoredTags;m_physics.SetBodyTags(info.body,info.tags);if(auto planet=m_planets.find(id);planet!=m_planets.end())planet->second->SetTags(info.tags);}
    // Every surviving entity returns to its definition's state at Full
    // fidelity (the policy re-decides on the next step). Destroyed entities
    // stay destroyed: destruction is permanent within a run.
    for (EntityRecord& e : m_entities) {
        if (e.lifecycle == EntityLifecycle::Destroyed) continue;
        const EntityPhysicalState authored = StateFromDefinition(e.definition);
        e.state = authored;
        e.coarseMotion = CoarseMotion::Settled;
        e.forcedFidelity.reset();
        if (e.fidelity == SimulationFidelity::Full) {
            const BodyHandle handle = m_dynamicBodies[e.slot].Handle();
            const auto mode=e.definition.body->motion;
            m_physics.SetMotionType(handle,mode==SceneBodyMotion::Dynamic?BodyMotionType::Dynamic:mode==SceneBodyMotion::Kinematic?BodyMotionType::Kinematic:BodyMotionType::Static,e.definition.body->mass,false);
            m_physics.ResetBody(handle, authored.position, authored.rotation);
            m_physics.SetLinearVelocity(handle, authored.linearVelocity);
            m_physics.SetAngularVelocity(handle, authored.angularVelocity);
            if(mode==SceneBodyMotion::Kinematic)m_physics.SetKinematicVelocity(handle,authored.linearVelocity,authored.angularVelocity);
            m_dynamicBodies[e.slot].SetPoseFromState(authored.position, authored.rotation);
            m_dynamicBodies[e.slot].SnapPresentation();
        } else {
            std::string error;
            InstantiateEntityBody(e, authored, &error);
            e.fidelity = SimulationFidelity::Full;
            e.lifecycle = EntityLifecycle::Active;
            e.dormantSinceSeconds = -1.0;
            ++e.reconstructions;
        }
    }
    if(m_hasScripts||std::any_of(m_extraEntities.begin(),m_extraEntities.end(),[](const auto& e){return bool(e.definition.characterMotor)||bool(e.definition.wheel)||bool(e.definition.powertrain)||bool(e.definition.weather);})){
        for(auto& e:m_extraEntities)if(e.authored&&e.lifecycle!=EntityLifecycle::Destroyed){
            SetEntityState(e.id,StateFromDefinition(e.definition));SetRuntimeTransform(e.id,e.definition.transform);
        }
        // Restore parent-local data independently of entity ordering. Physical
        // records hold the flattened authored baseline; no game rule is involved.
        for(auto& o:m_hierarchy.Objects())if(const auto* e=FindEntity(o.id))if(e->authored){
            auto local=e->definition.transform;
            if(o.parent){const auto* parent=RuntimeDefinition(o.parent);const auto* record=FindEntity(o.parent);
                if(parent){const auto p=record&&record->authored?record->definition.transform:parent->transform;
                    local.position=glm::inverse(p.rotation)*(local.position-p.position)/p.scale;
                    local.rotation=glm::inverse(p.rotation)*local.rotation;local.scale/=p.scale;}}
            o.transform=local;
        }
    }
    for(auto& [id,d]:m_scriptDefinitions)if(const auto* record=FindEntity(id))if(record->authored&&record->definition.wheel)d.wheel=record->definition.wheel;
    RefreshWheelParticipants();
    for(auto& [id,d]:m_scriptDefinitions)if(const auto* record=FindEntity(id))if(record->authored&&record->definition.powertrain)d.powertrain=record->definition.powertrain;
    RefreshPowertrainParticipants();
    for(auto& [id,d]:m_scriptDefinitions)if(const auto* record=FindEntity(id))if(record->authored&&record->definition.body&&d.body){
        d.body->enabled=record->definition.body->enabled;d.body->motion=record->definition.body->motion;
        m_physics.SetBodyEnabled(RuntimeBody(id),PlanetResidency::CollisionEnabled(m_planets,d,d.body->enabled));
    }
    ++m_entityVersion;
    RebuildCelestialParticipants();
    m_combustion.Reset();
    if(m_gridWater){Scene reset;for(const auto& object:ScriptObjects())reset.InsertObject(object);
        std::string error;if(!BuildGridWater(reset,error))throw std::runtime_error(error);}
    // Weather is reconstructed after authored owner poses and hierarchy have
    // been restored, so immediate queries see the reset field.
    for(const auto& o:ScriptObjects()){std::string error;RegisterWeather(o,error);}
}

std::string RuntimeWorld::NameOfBody(BodyHandle handle) const {
    for (std::size_t i = 0; i < m_dynamicBodies.size(); ++i) {
        if (m_dynamicBodies[i].IsLive() && m_dynamicBodies[i].Handle().id == handle.id) return m_dynamicVisuals[i].name;
    }
    return std::string();
}

// --- Milestone 29 -------------------------------------------------------

void RuntimeWorld::RefreshEntityIndex() const {
    const bool reset=m_entityIndexVersion==~0u||m_entityIndexMainSize>m_entities.size()||m_entityIndexExtraSize>m_extraEntities.size();
    if(reset){++m_metadataWork.indexRebuilds;m_entityIndex.clear();m_entityIndexMainSize=m_entityIndexExtraSize=0;}
    // Appends keep prior indices valid. Version changes for tags/motion do not
    // invalidate identity storage; removals and mutable access explicitly do.
    for(size_t i=m_entityIndexMainSize;i<m_entities.size();++i)m_entityIndex.emplace(m_entities[i].id,std::make_pair(false,i));
    for(size_t i=m_entityIndexExtraSize;i<m_extraEntities.size();++i)m_entityIndex.emplace(m_extraEntities[i].id,std::make_pair(true,i));
    m_entityIndexVersion=m_entityVersion;m_entityIndexMainSize=m_entities.size();m_entityIndexExtraSize=m_extraEntities.size();
}
const EntityRecord* RuntimeWorld::FindEntity(EntityId id) const {
    ++m_metadataWork.lookups;RefreshEntityIndex();auto it=m_entityIndex.find(id);if(it==m_entityIndex.end())return nullptr;
    return it->second.first?&m_extraEntities[it->second.second]:&m_entities[it->second.second];
}
EntityRecord* RuntimeWorld::FindEntity(EntityId id) {
    return const_cast<EntityRecord*>(static_cast<const RuntimeWorld&>(*this).FindEntity(id));
}

EntityId RuntimeWorld::EntityIdOfBody(BodyHandle handle) const {
    if(m_runtimeTerrain)if(auto owner=m_runtimeTerrain->OwnerOf(handle))return owner;
    for(const auto& [id,p]:m_planets)if(p->Owns(handle))return id;
    for(const auto& [id,c]:m_characters)if(c.motor.observationBody.id==handle.id&&RuntimeDefinition(id))return id;
    unsigned layer=0;CategoryMask mask=0;
    if (!handle.IsValid() || !m_physics.GetCollisionFilter(handle,layer,mask)) return kInvalidSceneObjectId;
    // Dense overlap queries repeatedly visit the same bodies in different orders.
    // Hint only a row number, never a world pointer or an ownership result. Each
    // live dynamic body belongs to one row. Recheck it after the world/generation
    // and special-owner checks above, even across reloads and slot reuse.
    static thread_local std::uint32_t rows[1024]{};
    auto& hint = rows[handle.id % 1024];
    const auto owns = [&](const EntityRecord& e) {
        if (e.lifecycle == EntityLifecycle::Destroyed) return false;
        const auto& body = m_dynamicBodies[e.slot];
        return body.IsLive() && body.Handle().id == handle.id;
    };
    if (hint < m_entities.size() && owns(m_entities[hint])) return m_entities[hint].id;
    for (const EntityRecord& e : m_entities) {
        if (owns(e)) {
            hint = static_cast<std::uint32_t>(&e - m_entities.data());
            return e.id;
        }
    }
    for(const auto& entry:m_entityCategories){
        // Dynamic entries retain authored category data while unloaded. Their
        // cached handle is not a live incarnation; only the loop above may
        // resolve them. This fallback supplies ordinary static bodies.
        if(entry.second.body.id!=handle.id)continue;
        const auto* entity=FindEntity(entry.first);
        if(entity && entity->slot!=std::numeric_limits<std::size_t>::max())continue;
        if(RuntimeDefinition(entry.first))return entry.first;
    }
    return kInvalidSceneObjectId;
}

bool RuntimeWorld::GetEntityState(EntityId id, EntityPhysicalState& outState) const {
    const EntityRecord* e = FindEntity(id);
    if (!e || e->lifecycle == EntityLifecycle::Destroyed) return false;
    if (e->slot == std::numeric_limits<std::size_t>::max()) { outState=e->state; return true; }
    if (e->fidelity == SimulationFidelity::Full) {
        const BodyHandle handle = m_dynamicBodies[e->slot].Handle();
        const BodyTransform transform = m_physics.GetTransform(handle);
        outState.position = transform.position;
        outState.rotation = transform.rotation;
        outState.linearVelocity = m_physics.GetLinearVelocity(handle);
        outState.angularVelocity = m_physics.GetAngularVelocity(handle);
    } else {
        outState = e->state;
    }
    return true;
}

void RuntimeWorld::ExcludeFromStaticVisibility(const StaticRenderable& object) {
    if (m_staticVisibility)
        m_staticVisibility->Exclude(std::size_t(&object - m_staticRenderables.data()));
}

bool RuntimeWorld::SetEntityState(EntityId id, const EntityPhysicalState& state) {
    if(!PlanarCommandAllowed(m_physics,RuntimeBody(id),{state.position,state.rotation},&state.linearVelocity,&state.angularVelocity))return false;
    EntityRecord* e = FindEntity(id);
    if (!e || e->lifecycle == EntityLifecycle::Destroyed) return false;
    if(PlanetGeography::Find(m_planets,id)) {
        const auto &pose=m_scriptDefinitions.at(id).transform;
        return state.position==pose.position &&
               std::min(glm::length(state.rotation-pose.rotation),glm::length(state.rotation+pose.rotation))<1e-5f &&
               state.linearVelocity==glm::vec3(0) && state.angularVelocity==glm::vec3(0);
    }
    if(m_runtimeTerrain&&m_runtimeTerrain->IsLandscape(id)){
        auto definition=m_scriptDefinitions.find(id);if(definition==m_scriptDefinitions.end())return false;
        auto transform=definition->second.transform;transform.position=state.position;transform.rotation=state.rotation;
        return SetRuntimePlacement(id,transform,true);
    }
    e->state = state;
    if(e->definition.characterMotor){auto t=RuntimeDefinition(id)->transform;t.position=state.position;t.rotation=state.rotation;
        SetRuntimeTransform(id,t);if(auto* motor=RuntimeCharacter(id))motor->velocity=state.linearVelocity;
    }
    if (e->slot == std::numeric_limits<std::size_t>::max()) {
        for(auto& r:m_staticRenderables)if(r.id==id){
            r.position=state.position;r.rotation=state.rotation;
            ExcludeFromStaticVisibility(r);
        }
        for(auto& b:m_staticBodies)if(b.id==id){m_physics.ResetBody(b.handle,state.position,state.rotation);b.position=state.position;b.rotation=state.rotation;}
        for(auto& a:m_audioEmitters)if(a.id==id){a.transform.position=state.position;a.transform.rotation=state.rotation;}
        for(auto& c:m_renderCameras)if(c.id==id){c.transform.position=state.position;c.transform.rotation=state.rotation;}
        return true;
    }
    e->coarseMotion = glm::length(state.linearVelocity) < kSettledLinearSpeed &&
                              glm::length(state.angularVelocity) < kSettledAngularSpeed
                          ? CoarseMotion::Settled
                          : CoarseMotion::Inertial;
    if (e->fidelity == SimulationFidelity::Full) {
        const BodyHandle handle = m_dynamicBodies[e->slot].Handle();
        m_physics.ResetBody(handle, state.position, state.rotation);
        m_physics.SetLinearVelocity(handle, state.linearVelocity);
        m_physics.SetAngularVelocity(handle, state.angularVelocity);
        if(m_physics.IsKinematicBody(handle))m_physics.SetKinematicVelocity(handle,state.linearVelocity,state.angularVelocity);
    }
    m_dynamicBodies[e->slot].SetPoseFromState(state.position, state.rotation);
    m_dynamicBodies[e->slot].SnapPresentation();
    return true;
}

bool RuntimeWorld::SetEntityFidelity(EntityId id, SimulationFidelity fidelity, std::string* outError) {
    EntityRecord* e = FindEntity(id);
    if (!e) {
        if (outError) *outError = "unknown entity id " + std::to_string(id);
        return false;
    }
    if (e->lifecycle == EntityLifecycle::Destroyed) {
        if (outError) *outError = "entity " + std::to_string(id) + " is destroyed";
        return false;
    }
    if (fidelity != SimulationFidelity::Full && (e->requiresFull||m_jointParticipants.count(id)||m_wheelParticipants.count(id)||m_powertrainParticipants.count(id))) {
        if (outError) *outError = "entity " + std::to_string(id) + " (" + e->name + ") has no reduced representation";
        return false;
    }
    if (fidelity == e->fidelity) return true;

    if (e->fidelity == SimulationFidelity::Full) {
        // Leaving Full: capture the live state, then release the body.
        GetEntityState(id, e->state);
        e->coarseMotion = glm::length(e->state.linearVelocity) < kSettledLinearSpeed &&
                                  glm::length(e->state.angularVelocity) < kSettledAngularSpeed
                              ? CoarseMotion::Settled
                              : CoarseMotion::Inertial;
        ReleaseEntityBody(*e);
        m_dynamicBodies[e->slot].SetPoseFromState(e->state.position, e->state.rotation);
        m_dynamicBodies[e->slot].SnapPresentation();
    } else if (fidelity == SimulationFidelity::Full) {
        // Reconstruction from the retained state.
        if (!InstantiateEntityBody(*e, e->state, outError)) return false;
        // SetColliderEnabled changes runtime intent. The entity record still
        // owns the authored flag for Stop, not the current visit's override.
        if (const auto* live=RuntimeDefinition(id); live && live->body &&
            live->body->enabled!=e->definition.body->enabled)
            m_physics.SetBodyEnabled(m_dynamicBodies[e->slot].Handle(),live->body->enabled);
        ++e->reconstructions;
    }
    e->fidelity = fidelity;
    e->lifecycle = fidelity == SimulationFidelity::Dormant ? EntityLifecycle::Unloaded : EntityLifecycle::Active;
    e->dormantSinceSeconds = fidelity == SimulationFidelity::Dormant ? m_simulationTime : -1.0;
    ++m_transitionsThisStep;
    ++m_entityVersion;
    if (e->definition.celestial) RebuildCelestialParticipants();
    return true;
}

bool RuntimeWorld::ForceEntityFidelity(EntityId id, std::optional<SimulationFidelity> fidelity, std::string* outError) {
    EntityRecord* e = FindEntity(id);
    if (!e) {
        if (outError) *outError = "unknown entity id";
        return false;
    }
    e->forcedFidelity = fidelity;
    if (fidelity) return SetEntityFidelity(id, *fidelity, outError);
    return true;
}

bool RuntimeWorld::ValidateEntityDestruction(EntityId id, std::string& error) const {
    auto host=m_planets.find(id);
    if((host!=m_planets.end() && host->second->surface.settings.geography) || PlanetGeography::Find(m_planets,id)){
        error="Remove the construction and its geographic recipe together in the editor.";
        return false;
    }
    if (HasPendingParticleImpacts(id)) {
        error = "consume reliable particle impacts before destroying their emitter/receiver";
        return false;
    }
    const EntityRecord* e = FindEntity(id);
    if (!e) {
        error = "unknown entity id " + std::to_string(id);
        return false;
    }
    if (e->lifecycle == EntityLifecycle::Destroyed) return true;
    for(const auto& [other,definition]:m_scriptDefinitions)
        if(other!=id&&definition.landscape&&definition.landscape->planet==id){
            const auto* dependent=FindEntity(other);
            if(!dependent||dependent->lifecycle!=EntityLifecycle::Destroyed){
                error="remove the planet's geographic terrain patches before destroying its owner";
                return false;
            }
        }
    if(!TerrainV2::CanDetachPatch(e->definition,m_assets?m_assets->Assets():nullptr,error))
        return false;
    if(m_gridWater && m_gridWater->Find(id)) {
        error="grid-water owners are resident domains; drain/remove the authored component outside Play instead of destroying conserved live water";
        return false;
    }
    const bool ownedComponent = e->slot == std::numeric_limits<std::size_t>::max() &&
        (e->definition.gravity || e->definition.atmosphere ||
         e->definition.fluidVolume || e->definition.audioListener);
    if (e->definition.combustible || ownedComponent) {
        error = "entity " + std::to_string(id) + " (" + e->name + ") cannot be destroyed at runtime";
        return false;
    }
    return true;
}

bool RuntimeWorld::DestroyEntity(EntityId id, std::string* outError) {
    std::string error;
    if (!ValidateEntityDestruction(id, error)) { if (outError) *outError = error; return false; }
    // Retire incident joints while their owners and both handles are still
    // resolvable. A surviving owner must not save a reference to a dead body.
    if(m_jointOwners.count(id)||m_jointParticipants.count(id)){
        for(auto it=m_jointOwners.begin();it!=m_jointOwners.end();){
            const auto owner=*it++;
            const auto* definition=RuntimeDefinition(owner);
            if(definition&&definition->joint&&(owner==id||definition->joint->bodyA==id||definition->joint->bodyB==id))
                SetRuntimeJoint(owner,{},true,error);
        }
    }
    if(m_runtimeTerrain)m_runtimeTerrain->Remove(id);
    m_planets.erase(id);m_weather.erase(id);m_weatherResponses.erase(id);
    m_spawnedPrefabs.erase(id);
    for(auto it=spawnStates.begin();it!=spawnStates.end();)if(it->first.first==id)it=spawnStates.erase(it);else++it;
    m_wheels.erase(id);m_wheelOwners.erase(id);RefreshWheelParticipants();
    m_powertrains.erase(id);m_powertrainOwners.erase(id);RefreshPowertrainParticipants();
    RemoveDeformable(id);m_deformableOwners.erase(id);
    LeaveRagdoll(id,0,error);m_physicalAnimations.erase(id);m_balances.erase(id);
    // Checkpoint preparation waits for every registered skeleton. A retired
    // owner must disappear from both playback and the readiness inventory.
    m_animationOwners.erase(id);
    m_animationInstances.erase(id);
    m_ragdollAutostarted.erase(id);
    m_ragdollReturns.erase(id);
    EntityRecord* e = FindEntity(id);
    if (e->lifecycle == EntityLifecycle::Destroyed) return true;
    const bool extra=e->slot==std::numeric_limits<std::size_t>::max();
    if (e->definition.body)
        UpdatePhysicalMaterialPin(m_assets,m_referencedAssets,m_regionAssets,id,
                                  e->definition.body->physicalMaterial,{});
    if(!extra)ReleaseEntityBody(*e);
    else {
        for(auto& b:m_staticBodies)if(b.id==id)m_physics.DestroyBody(b.handle);
        const auto eraseId=[id](auto& values){values.erase(std::remove_if(values.begin(),values.end(),[id](const auto& v){return v.id==id;}),values.end());};
        eraseId(m_staticBodies);eraseId(m_staticRenderables);eraseId(m_staticLights);
        if (auto categories = m_entityCategories.find(id); categories != m_entityCategories.end())
            categories->second.staticPose = false;
    }
    ShutdownParticleEmitter(id);
    m_particleEmitters.erase(std::remove_if(m_particleEmitters.begin(),m_particleEmitters.end(),[&](const auto& e){return e.id==id;}),m_particleEmitters.end());
    ReleaseEntityAudio(id);
    if(m_ui)m_ui->RemoveOwner(id);
    m_spriteAnimationOwners.erase(id);m_spriteSteps.erase(id);
    ReleaseRenderResources(id);
    m_basicWaterOwners.erase(id);
    RemoveHair(id);
    m_navigationOwners.erase(id);
    e->lifecycle = EntityLifecycle::Destroyed;
    if(m_scripts&&m_scriptOwners.count(id))m_scripts->InvalidateRuntimeSchedule();
    if (m_cameraRenderer) for (auto& camera : m_renderCameras) {
        if (camera.id == id) { m_cameraRenderer->DestroyRenderTarget(camera.target); camera.target = {}; }
    }
    m_staticLights.erase(std::remove_if(m_staticLights.begin(),m_staticLights.end(),[id](const auto& light){return light.id==id;}),m_staticLights.end());
    e->fidelity = SimulationFidelity::Dormant;
    if(!extra)m_dynamicVisuals[e->slot].hasRender = false;
    m_wheels.erase(id);
    ++m_entityVersion;
    if (e->definition.celestial) RebuildCelestialParticipants();
    return true;
}

EntityId RuntimeWorld::AllocateRuntimeEntityId() {
    return m_nextRuntimeId++;
}

void RuntimeWorld::SetNextRuntimeEntityId(EntityId next) {
    m_nextRuntimeId = std::max(next, kRuntimeEntityIdBase);
    for (const EntityRecord& e : m_entities) {
        if (!e.authored && e.id >= m_nextRuntimeId) m_nextRuntimeId = e.id + 1;
    }
}

bool RuntimeWorld::ValidateEntityDefinition(const SceneObject& definition, std::string& error) {
    const auto singleLine = [](const std::string& value) {
        return value.find_first_of("\r\n") == std::string::npos && value.find('\0') == std::string::npos;
    };
    if (!singleLine(definition.name) ||
        (definition.render && (!singleLine(definition.render->meshAsset) ||
                               !singleLine(definition.render->shadowMeshAsset) || !singleLine(definition.render->textureAsset)))) {
        error = "runtime entity strings must be single-line and contain no NUL bytes";
        return false;
    }
    // Finite fields / enum validation follows the canonical authored schema.
    // Check the smaller subset runtime creation can actually instantiate below.
    Scene validation;
    if(definition.joint&&(!definition.joint->bodyA||definition.joint->bodyA==definition.joint->bodyB||!ValidJointSettings(definition.joint->settings))){error="invalid runtime joint settings";return false;}
    if(definition.wheel){if(!ValidateWheelSettings(*definition.wheel,error))return false;if(definition.body||definition.characterMotor||definition.ragdoll||definition.deformable||definition.socket||definition.transform.scale!=glm::vec3(1)){error="wheel owns visual placement; no other motion producer or non-unit scale is allowed";return false;}}
    SceneObject copy = definition;
    // Cross-body references are checked at scene/batch/save preflight, not in
    // this one-object component validator.
    copy.joint.reset();
    copy.wheel.reset();
    if(definition.powertrain&&!ValidatePowertrainSettings(*definition.powertrain,error))return false;
    copy.powertrain.reset();
    if(copy.landscape&&copy.landscape->planet){
        if(copy.landscape->planet==definition.id){error="planet terrain cannot replace its own producer";return false;}
        // The isolated schema uses identity 1. Preserve the reference kind,
        // without turning a legitimate external planet 1 into a self-reference.
        // Its actual endpoint is checked when the terrain is bound to the world.
        copy.landscape->planet=2;
    }
    copy.id = 1;
    validation.InsertObject(copy);
    std::string fingerprint;
    if (!ComputeSceneFingerprint(validation, fingerprint, error)) return false;
    if (definition.combustible || definition.atmosphere || definition.fluidVolume ||
        definition.audioListener || definition.gravity ||
        (definition.body && (definition.body->shape==SceneShape::Mesh))) {
        error="runtime creation supports prop bodies/render/light/audio-emitter/render-camera/celestial components; scene-global and gameplay ownership components remain scene-authored";
        return false;
    }
    std::string block;WriteSceneObjectBlock(copy,block);std::vector<std::string> lines;
    std::istringstream in(block);std::string line;while(std::getline(in,line))lines.push_back(line);
    size_t index=0;SceneObject parsed;if(!ParseSceneObjectBlock(lines,index,parsed,error))return false;
    if (!definition.body) return true;
    const auto positive = [](const glm::vec3& v) { return v.x > 0 && v.y > 0 && v.z > 0; };
    const auto& b = *definition.body;
    const float norm = glm::dot(definition.transform.rotation, definition.transform.rotation);
    if (!(b.mass > 0) || !std::isfinite(1.0f / b.mass) || !(norm > 0) || !std::isfinite(norm) ||
        b.friction < 0 || b.restitution < 0 || b.restitution > 1 ||
        (b.shape == SceneShape::Box && !positive(b.halfExtents)) ||
        (b.shape == SceneShape::Sphere && !(b.radius > 0)) ||
        (b.shape == SceneShape::Compound && b.compoundBoxes.empty())) {
        error = "invalid runtime body mass, geometry, material or rotation";
        return false;
    }
    for (const auto& box : b.compoundBoxes) {
        if (!ValidAxialChild(box)) { error="invalid axial compound child";return false; }
        if (box.type==ShapeType::Box&&!positive(box.halfExtents)) { error = "compound half-extents must be positive"; return false; }
    }
    if (definition.render && (
        (definition.render->shape == SceneShape::Compound && b.shape != SceneShape::Compound))) {
        error = "render geometry is incompatible with the runtime body";
        return false;
    }
    return true;
}

bool RuntimeWorld::ValidateEntityCreation(const SceneObject& definition, std::string& error) const {
    if (!m_built) { error = "no world"; return false; }
    if(!ValidateCollisionPlacement(definition,error))return false;
    if(definition.ui&&definition.ui->enabled){
        const auto* db=m_assets?m_assets->Assets():nullptr;const auto* asset=db?db->Find(definition.ui->asset):nullptr;UIDocument doc;
        if(!asset||asset->missing||asset->type!=AssetType::UI){error="missing UI document asset";return false;}
        if(!LoadUIDocument(asset->path,doc,error)||!ValidateUIAssets(doc,*db,error))return false;
        if(m_ui&&m_ui->Find(definition.ui->name)){error="duplicate runtime UI document name";return false;}
    }
    Scene classified;auto classifiedDefinition=definition;
    if(!classifiedDefinition.id)classifiedDefinition.id=1;
    classified.InsertObject(classifiedDefinition);
    if(!ValidateSceneClassification(classified,m_categories,error))return false;
    if (!ValidateEntityDefinition(definition, error) || !ValidateVisualAssets(definition, error)) return false;
    if(definition.navigationSurface&&definition.navigationSurface->enabled&&!definition.landscape){auto* asset=m_assets&&m_assets->Assets()?m_assets->Assets()->Find(definition.navigationSurface->asset):nullptr;if(!asset||asset->missing||asset->type!=AssetType::Navigation){error="missing/wrong-type navigation asset";return false;}}
    if((definition.navigationAgent&&!m_navigation->Configuration().profiles.count(definition.navigationAgent->profile))||(definition.navigationLink&&!m_navigation->Configuration().areas.names.count(definition.navigationLink->area))){error="unknown navigation profile/area";return false;}

    if (definition.render && definition.render->textureCamera) {
        const SceneObjectId reference = definition.render->textureCamera;
        const bool present = std::any_of(m_renderCameras.begin(), m_renderCameras.end(), [reference](const RenderCamera& camera) { return camera.id == reference; });
        // References identify authored camera definitions, not live GPU images.
        // Destroyed cameras resolve to the ordinary white fallback, including
        // when a validated delta destroys a camera before creating its consumer.
        if (!present || !definition.render->textureAsset.empty()) {
            error = "runtime texture references no authored camera or conflicts with an asset texture"; return false;
        }
    }
    const EntityId id = definition.id == kInvalidSceneObjectId ? m_nextRuntimeId : definition.id;
    if (id < kRuntimeEntityIdBase || id >= static_cast<EntityId>(std::numeric_limits<std::int64_t>::max())) {
        error = "runtime-created entity id is outside the allocatable runtime range";
        return false;
    }
    if (FindEntity(id)) { error = "entity id " + std::to_string(id) + " already exists"; return false; }
    return true;
}

EntityId RuntimeWorld::CreateEntity(const SceneObject& definitionIn, const EntityPhysicalState* state,
                                    std::string* outError) {
    std::string error;
    if (!ValidateEntityCreation(definitionIn, error)) { if (outError) *outError = error; return kInvalidSceneObjectId; }
    SceneObject definition = definitionIn;
    if (definition.id == kInvalidSceneObjectId) definition.id = m_nextRuntimeId;
    auto local=definition;
    if(!state&&definition.parent){
        const auto* parent=m_hierarchy.Find(definition.parent);
        SceneTransform parentPose;
        if(parent)parentPose=PresentedTransform(parent->id,parent->transform,1.0f);
        else {EntityPhysicalState p;if(!GetEntityState(definition.parent,p)){if(outError)*outError="unknown runtime parent";return 0;}parentPose.position=p.position;parentPose.rotation=p.rotation;}
        definition.transform.position=parentPose.position+parentPose.rotation*(parentPose.scale*local.transform.position);
        definition.transform.rotation=glm::normalize(parentPose.rotation*local.transform.rotation);definition.transform.scale*=parentPose.scale;
    }
    if(state){definition.transform.position=state->position;definition.transform.rotation=state->rotation;
        if(definition.body){definition.body->initialLinearVelocity=state->linearVelocity;definition.body->initialAngularVelocity=state->angularVelocity;}}
    Scene batch;batch.Settings()=m_settings;batch.InsertObject(definition);
    FidelityPolicyContext context;
    const auto before=m_referencedAssets.size();
    if(!AppendSceneObjects(batch,false,context,error)){
        m_regionAssets[definition.id]={m_referencedAssets.begin()+before,m_referencedAssets.end()};
        RemoveRegionObject(definition.id);
        if(outError)*outError=error;
        return 0;
    }
    if(!definition.body||definition.body->motion==SceneBodyMotion::Static){
        EntityRecord e;e.id=definition.id;e.name=definition.name;e.definition=definition;e.authored=false;
        e.requiresFull=true;e.state=StateFromDefinition(definition);e.slot=std::numeric_limits<std::size_t>::max();
        m_extraEntities.push_back(e);
        ++m_entityVersion; // Publish non-dynamic owners to versioned metadata consumers too.
    }
    // Interest eviction uses the same hard removal path as region unloading.
    if(NetworkClient() && before<m_referencedAssets.size())
        m_regionAssets[definition.id]={m_referencedAssets.begin()+before,m_referencedAssets.end()};
    FindEntity(definition.id)->definition=local;
    m_hierarchy.InsertObject(local);
    if(state)SetEntityState(definition.id,*state);
    m_nextRuntimeId=std::max(m_nextRuntimeId,definition.id+1);
    return definition.id;
}

EntityId RuntimeWorld::SpawnPrefab(const AssetId& asset,const SceneTransform& placement,std::string& error,const PrefabSpawnOptions& options) {
    if(!m_assets||!m_assets->Assets()){error="no project asset database";return 0;}
    Scene source;if(!LoadPrefab(*m_assets->Assets(),asset,source,error))return 0;
    Scene instance;instance.SetNextId(m_nextRuntimeId);SceneObjectId root=0;
    if(!InstantiatePrefab(instance,source,asset,placement,root,error))return 0;
    auto* rootDefinition=instance.Find(root);if(!rootDefinition){error="prefab root missing";return 0;}
    if(options.scripts.size()>256){error="prefab initialization exceeds 256 script slots";return 0;}
    auto finite=[](glm::vec3 v){return std::isfinite(glm::dot(v,v));};if((options.velocity&&!finite(*options.velocity))||(options.angularVelocity&&!finite(*options.angularVelocity))){error="finite initial motion required";return 0;}
    if((options.velocity||options.angularVelocity)&&(!rootDefinition->body||rootDefinition->body->motion==SceneBodyMotion::Static)){error="initial motion requires a dynamic or kinematic prefab root";return 0;}
    if(options.velocity)rootDefinition->body->initialLinearVelocity=*options.velocity;
    if(options.angularVelocity)rootDefinition->body->initialAngularVelocity=*options.angularVelocity;
    std::map<std::pair<EntityId,uint64_t>,std::string> states;std::set<std::pair<EntityId,uint64_t>> initialized;
    for(const auto& init:options.scripts){auto target=root;if(init.source){auto found=rootDefinition->prefabIds.find(init.source);if(found==rootDefinition->prefabIds.end()){error="unknown prefab source entity";return 0;}target=found->second;}auto* object=instance.Find(target);auto slot=std::find_if(object->scripts.begin(),object->scripts.end(),[&](const auto& v){return v.id==init.slot;});if(slot==object->scripts.end()||!slot->enabled||!initialized.emplace(target,init.slot).second){error="unknown/disabled/duplicate prefab script slot";return 0;}
        if(!init.properties.empty())slot->properties=init.properties;
        std::string schema;if(!ScriptSystem::Inspect(*m_assets->Assets(),slot->asset,schema,error))return 0;std::vector<ScriptProperty> fields;if(!ScriptSystem::ReadProperties(schema,slot->properties,fields,error))return 0;
        for(auto id:ScriptSystem::PropertyEntities(slot->properties))if(id&&!instance.Find(id)&&(!RuntimeDefinition(id)||!IsPublished(id))){error="initial properties contain stale/unpublished entity reference";return 0;}
        if(init.state.size()>65536||!ScriptSystem::ValidateJson(init.state,error,false))return 0;
        states[{target,init.slot}]=init.state;
    }
    Scene flat;if(!FlattenHierarchy(instance,flat,error))return 0;
    if(!ValidateSceneClassification(flat,m_categories,error))return 0;
    // Complete preflight before creating any member. The resolved hierarchy is
    // ordinary data; runtime state and saved creations never depend on a live source.
    for(auto& o:flat.Objects()){
        o.prefabAsset.clear();o.prefabRoot=o.prefabSource=0;o.prefabIds.clear();o.prefabOverrides.clear();
        if(!ValidateCollisionPlacement(o,error)||!ValidateEntityDefinition(o,error)||!ValidateVisualAssets(o,error))return 0;
    }
    for(const auto& o:instance.Objects())if(o.wheel)m_wheelParticipants.insert(o.wheel->chassis);
    for(const auto& o:instance.Objects())if(o.powertrain)for(auto id:PowertrainReferences(*o.powertrain))m_powertrainParticipants.insert(id);
    for(const auto& o:instance.Objects())if(o.joint){m_jointParticipants.insert(o.joint->bodyA);if(o.joint->bodyB)m_jointParticipants.insert(o.joint->bodyB);}
    std::vector<EntityId> created;
    std::set<SceneObjectId> pending;
    for(const auto& o:instance.Objects())pending.insert(o.id);
    while(!pending.empty()){
        bool progress=false;
        for(const auto& original:instance.Objects())if(pending.count(original.id)&&(!original.parent||!pending.count(original.parent))){
            auto o=original;o.prefabAsset.clear();o.prefabRoot=o.prefabSource=0;o.prefabIds.clear();o.prefabOverrides.clear();
            if(o.render&&o.render->textureCamera&&pending.count(o.render->textureCamera))continue;
            auto id=CreateEntity(o,nullptr,&error);
            if(!id){for(auto prior:created)DestroyEntity(prior);return 0;}
            pending.erase(id);created.push_back(id);progress=true;
        }
        if(!progress){error="cyclic runtime camera/parent creation dependencies";for(auto prior:created)DestroyEntity(prior);return 0;}
    }
    if(options.angularVelocity){EntityPhysicalState state;if(GetEntityState(root,state)){state.angularVelocity=*options.angularVelocity;SetEntityState(root,state);}}
    if(created.size()==1)m_spawnedPrefabs.emplace(root,asset);
    spawnStates.insert(states.begin(),states.end());
    SynchronizeJoints();
    return root;
}

SceneTransform RuntimeWorld::PresentedTransform(SceneObjectId id,const SceneTransform& fallback,float alpha) const {
    return ResolveTransform(id,fallback,alpha,true);
}
SceneTransform RuntimeWorld::PresentedTransform(const SceneObject& definition, float alpha) const {
    return ResolveTransform(definition.id, definition.transform, alpha, true, &definition);
}
SceneTransform RuntimeWorld::SimulationTransform(SceneObjectId id,const SceneTransform& fallback) const {
    return ResolveTransform(id,fallback,1,false);
}
SceneTransform RuntimeWorld::ResolveTransform(SceneObjectId id,const SceneTransform& fallback,float alpha,bool remotePresentation,
                                             const SceneObject* definition) const {
    if(remotePresentation&&m_network){auto t=fallback;if(m_network->Presentation(id,t))return t;}
    if(auto wheel=m_wheels.find(id);wheel!=m_wheels.end()&&wheel->second.state.available){
        const auto& v=wheel->second;auto t=fallback;const float fraction=std::clamp(alpha,0.f,1.f);
        t.position=glm::mix(v.previous.center,v.state.center,fraction);t.rotation=glm::normalize(glm::slerp(v.previous.rotation,v.state.rotation,fraction));return t;
    }
    if (const auto* d = definition ? definition : RuntimeDefinition(id); d && d->socket && d->socket->enabled) {
        const auto& socket=*d->socket;auto it=m_animationInstances.find(socket.target);
        if(it!=m_animationInstances.end()&&it->second.asset){const auto& s=it->second.asset->skeleton;int n=FindSkeletonJoint(s,socket.joint);
            if(n>=0&&size_t(n)<it->second.finalPose.local.size())if(const auto* target=RuntimeDefinition(socket.target)){
                auto root=ResolveTransform(socket.target,target->transform,alpha,remotePresentation,target);auto model=glm::translate(glm::mat4(1),root.position)*glm::mat4_cast(root.rotation)*glm::scale(glm::mat4(1),root.scale);auto matrix=model*ResolveJointMatrix(s,PresentedAnimationPose(socket.target,alpha),n);JointTransform joint;std::string error;
                if(DecomposeRigidPose(matrix,joint,error)){SceneTransform t;t.position=joint.translation+joint.rotation*(joint.scale*socket.offset.position);t.rotation=glm::normalize(joint.rotation*socket.offset.rotation);t.scale=joint.scale*socket.offset.scale;return t;}
            }
        }
    }
    if(auto physical=m_ragdolls.find(id);physical!=m_ragdolls.end()&&physical->second.physicalControlled&&!physical->second.partial&&physical->second.presentationReady){
        const auto& instance=physical->second;auto transform=instance.currentPresentation;const float fraction=std::clamp(alpha,0.f,1.f);
        transform.position=glm::mix(instance.previousPresentation.position,transform.position,fraction);
        transform.rotation=glm::normalize(glm::slerp(instance.previousPresentation.rotation,transform.rotation,fraction));
        transform.scale=glm::mix(instance.previousPresentation.scale,transform.scale,fraction);return transform;
    }
    auto character=m_characters.find(id);
    if(character!=m_characters.end()){
        auto t=fallback;const auto& c=character->second;
        t.position=glm::mix(c.previous.position,c.motor.position,alpha);
        t.rotation=glm::normalize(glm::slerp(c.previous.rotation,c.motor.orientation,alpha));return t;
    }

    const auto* e = FindEntity(id);
    if(e&&e->slot!=std::numeric_limits<std::size_t>::max()){
        const auto& body=m_dynamicBodies[e->slot];auto t=fallback;
        t.position=body.GetPresentedPosition(alpha);t.rotation=body.GetPresentedOrientation(alpha);return t;
    }
    // Physical children are independent ordinary bodies; hierarchy is not a
    // hidden constraint. Body-free visual/audio/light/camera children follow.
    // The indexed handle selects the live solver pose without scanning owners.
    if (const auto categories = m_entityCategories.find(id);
        categories != m_entityCategories.end() && categories->second.staticPose) {
        auto t = fallback;
        const auto pose = m_physics.GetTransform(categories->second.body);
        t.position = pose.position;
        t.rotation = pose.rotation;
        return t;
    }
    const auto* local=m_hierarchy.Find(id);
    if(local&&local->parent){
        const auto* parent=m_hierarchy.Find(local->parent);
        if(parent){auto p=ResolveTransform(parent->id,parent->transform,alpha,remotePresentation);auto t=local->transform;
            t.position=p.position+p.rotation*(p.scale*t.position);t.rotation=glm::normalize(p.rotation*t.rotation);t.scale=p.scale*t.scale;return t;}
    }
    if(e){auto t=fallback;t.position=e->state.position;t.rotation=e->state.rotation;return t;}
    return local?local->transform:fallback;
}

bool RuntimeWorld::DestroyHierarchy(EntityId root,std::string& error) {
    std::vector<EntityId> ids{root};
    for(size_t i=0;i<ids.size();++i){
        for(const auto& o:ScriptObjects())if(o.parent==ids[i]&&std::find(ids.begin(),ids.end(),o.id)==ids.end())ids.push_back(o.id);
    }
    for(auto id:ids)if(!ValidateEntityDestruction(id,error))return false;
    for(auto it=ids.rbegin();it!=ids.rend();++it)if(!DestroyEntity(*it,&error))return false;
    return true;
}

void RuntimeWorld::SetFidelityPolicy(std::unique_ptr<FidelityPolicy> policy) {
    m_policy = std::move(policy);
}

void RuntimeWorld::EvaluateFidelityPolicy(const FidelityPolicyContext& context, const std::vector<EntityId>& pinned) {
    m_transitionsThisStep = 0;
    if (!m_policy) return;
    for (EntityRecord& e : m_entities) {
        if (e.lifecycle == EntityLifecycle::Destroyed || !e.managed || e.requiresFull || m_jointParticipants.count(e.id) || m_wheelParticipants.count(e.id) || m_powertrainParticipants.count(e.id) || e.forcedFidelity) continue;
        if (std::find(pinned.begin(), pinned.end(), e.id) != pinned.end()) {
            if (e.fidelity != SimulationFidelity::Full) SetEntityFidelity(e.id, SimulationFidelity::Full);
            continue;
        }
        FidelityPolicyEntity view;
        view.id = e.id;
        view.current = e.fidelity;
        EntityPhysicalState state;
        GetEntityState(e.id, state);
        view.position = state.position;
        view.linearVelocity = state.linearVelocity;
        const SimulationFidelity desired = m_policy->Desired(view, context);
        if (desired != e.fidelity) SetEntityFidelity(e.id, desired);
    }
}

RuntimeWorld::LifecycleCounts RuntimeWorld::CountLifecycle() const {
    LifecycleCounts counts;
    for (const EntityRecord& e : m_entities) {
        if (e.lifecycle == EntityLifecycle::Destroyed) ++counts.destroyed;
        else if (e.fidelity == SimulationFidelity::Full) ++counts.full;
        else if (e.fidelity == SimulationFidelity::Coarse) ++counts.coarse;
        else ++counts.dormant;
    }
    counts.physicsBodies = m_physics.AliveBodyCount();
    counts.dynamicPhysicsBodies = m_physics.DynamicBodyCount();
    counts.transitionsThisStep = m_transitionsThisStep;
    return counts;
}





void RuntimeWorld::ReleasePresentationTargets() {
    // A replacement graphics context can restart resource generations.
    m_staticVisibility.reset();
    if (m_players) m_players->ReleasePresentationTargets();
    if (!m_cameraRenderer) return;
    for (auto& camera : m_renderCameras) {
        m_cameraRenderer->DestroyRenderTarget(camera.target);
        camera.target = {};
        camera.targetSize = {};
        camera.error.clear();
        camera.allocationAttempted = false;
    }
    m_cameraRenderer = nullptr;
}

void RuntimeWorld::Destroy() {
    m_regionPending.clear();m_regionKinematicCommands.clear();m_regionAssets.clear();m_composed=false;
 JUDAS_PROFILE_SCOPE("World destroy"); PerformanceProfiler::Get().Boundary("World destroy");
    m_scripts.reset();m_network.reset();m_players.reset();m_planets.clear();
    EndWeatherAudio();m_weather.clear();m_weatherResponses.clear();m_weatherShelter={};weatherQuality=1;m_weatherWork={};
    m_pendingOrigin.reset();m_originRevision=0;m_originError.clear();spawnStates.clear();m_spawnedPrefabs.clear();
    m_ragdolls.clear();m_ragdollReturns.clear();m_ragdollAutostarted.clear();
    ClearDeformables();m_deformableOwners.clear();
    ClearCharacters();
    m_spriteAnimationOwners.clear();m_spriteSteps.clear();m_animationInstances.clear();m_physicalAnimations.clear();m_balances.clear();m_animationOwners.clear();
    m_jointOwners.clear();m_jointParticipants.clear();m_runtimeJoints.clear();m_wheels.clear();m_wheelOwners.clear();m_wheelParticipants.clear();m_powertrains.clear();m_powertrainOwners.clear();m_powertrainParticipants.clear();
    m_runtimeTerrain.reset();m_basicWaterOwners.clear();m_navigation.reset();m_navigationOwners.clear();m_ui.reset();m_localization.reset();pointerCapture=false;m_scriptDefinitions.clear();m_scriptOwners.clear();m_characterOwners.clear();m_touchEntityHistory.clear();m_touchArticulationHistory.clear();m_hasScripts=false;m_hasNavigation=false;m_hasPlanarPhysics=false;
    EndAudio();
    ShutdownParticleEmitter(0);
    m_particleEmitters.clear();
    m_audioEmitters.clear();m_audioZones.clear();m_audioIdentities.clear();m_audioListener.reset();m_audioSystem=nullptr;
    if (!m_built) return;
    ReleasePresentationTargets();
    m_renderCameras.clear(); m_cameraFrame = 0;
    // Scripts and subsystem consumers have finished above. No physical actor
    // survives this whole-world retirement: Shutdown below owns every remaining
    // body/joint. Individual DestroyBody calls would repeatedly wake the same
    // dense contact island just before deleting it. Ordinary in-game removal
    // still uses DestroyBody and keeps its normal wake/invalidation semantics.

    m_gridWater.reset();
    m_physics.Shutdown();

    m_dynamicBodies.clear();
    m_dynamicVisuals.clear();
    m_entities.clear();
    m_entityCategories.clear();
    m_policy.reset();
    m_nextRuntimeId = kRuntimeEntityIdBase;
    m_entityVersion = 0;m_entityIndex.clear();m_entityIndexVersion=~0u;
    m_transitionsThisStep = 0;
    m_simulationTime = 0.0;
    m_staticBodies.clear();
    m_staticRenderables.clear();
    m_staticLights.clear();
    m_gravityMap = GravityContextMap();
    m_gravityFields.clear();
    m_gravityVolumes.clear();
    m_gravityRegions.clear();
    m_celestial.reset();
    m_celestialParticipants.clear();
    m_pointMassSources.clear();
    m_atmosphere.reset();
    m_combustion.Clear();
    m_combustibles.clear();
    if (m_assets) {
        for (const AssetId& id : m_referencedAssets) m_assets->ReleaseRef(id);
    }
    m_referencedAssets.clear();
    if(m_assets){for(const auto& [id,assets]:m_renderAssetDemand)for(const auto& a:assets)m_assets->ReleaseRef(a);if(!m_runtimeEnvironmentAsset.empty())m_assets->ReleaseRef(m_runtimeEnvironmentAsset);}
    m_renderAssetDemand.clear();m_runtimeEnvironmentAsset.clear();
    m_assets = nullptr;
    m_hierarchy.Clear();
    m_extraEntities.clear();
    m_baselineFingerprint.clear();
    m_built = false;
}

TextureHandle RuntimeWorld::CameraTexture(SceneObjectId id) const {
    if (!id || !m_cameraRenderer) return {};
    if (const auto* entity = FindEntity(id)) if (entity->lifecycle == EntityLifecycle::Destroyed) return {};
    for (const auto& c : m_renderCameras) if (c.id == id) return m_cameraRenderer->RenderTargetTexture(c.target);
    return {};
}


CategoryMask RuntimeWorld::TagsOf(EntityId id)const{
    const auto it=m_entityCategories.find(id);const auto* entity=FindEntity(id);
    return it==m_entityCategories.end()||(entity&&entity->lifecycle==EntityLifecycle::Destroyed)?0:it->second.tags;
}
unsigned RuntimeWorld::RenderLayerOf(EntityId id)const{const auto it=m_entityCategories.find(id);return it==m_entityCategories.end()?0:it->second.renderLayer;}
bool RuntimeWorld::AddTag(EntityId id,unsigned tag){
    auto it=m_entityCategories.find(id);const auto* entity=FindEntity(id);
    if(it==m_entityCategories.end()||!m_categories.tags.names.count(tag)||(entity&&entity->lifecycle==EntityLifecycle::Destroyed))return false;
    it->second.tags|=CategoryBit(tag);m_physics.SetBodyTags(it->second.body,it->second.tags);
    if(auto planet=m_planets.find(id);planet!=m_planets.end())planet->second->SetTags(it->second.tags);
    // A motor's query capsule is separate from its ordinary rigid body. Do
    // not instantiate a lazy motor here; construction publishes TagsOf(id).
    if(auto motor=m_characters.find(id);motor!=m_characters.end())
        m_physics.SetBodyTags(motor->second.motor.observationBody,it->second.tags);
    return true;
}
bool RuntimeWorld::RemoveTag(EntityId id,unsigned tag){
    auto it=m_entityCategories.find(id);if(it==m_entityCategories.end()||tag>=64)return false;
    it->second.tags&=~CategoryBit(tag);m_physics.SetBodyTags(it->second.body,it->second.tags);
    if(auto planet=m_planets.find(id);planet!=m_planets.end())planet->second->SetTags(it->second.tags);
    // A motor's query capsule is separate from its ordinary rigid body. Do
    // not instantiate a lazy motor here; construction publishes TagsOf(id).
    if(auto motor=m_characters.find(id);motor!=m_characters.end())
        m_physics.SetBodyTags(motor->second.motor.observationBody,it->second.tags);
    return true;
}
std::vector<EntityId> RuntimeWorld::QueryEntities(CategoryMask required,CategoryMask excluded,const std::vector<EntityId>* candidates)const{
    std::vector<EntityId> result;
    for(const auto& [id,info]:m_entityCategories){
        if(candidates&&std::find(candidates->begin(),candidates->end(),id)==candidates->end())continue;
        if(!IsPublished(id))continue;
        const auto* e=FindEntity(id);if(e&&e->lifecycle==EntityLifecycle::Destroyed)continue;
        if((info.tags&required)==required&&!(info.tags&excluded))result.push_back(id);
    }
    return result;
}

bool RuntimeWorld::SetNavigationObstacleSettings(EntityId id,const NavigationObstacleSettings& settings,std::string& error){
    const auto* definition=RuntimeDefinition(id);
    if(!definition||!definition->navigationObstacle)return false;
    SceneObject candidate;
    candidate.navigationObstacle=settings;
    // Keep live edits in the editor's local-obstacle scale. The tile cache
    // enumerates grid coordinates across the complete obstacle AABB.
    constexpr float maxExtent=100;
    if(!ValidateNavigationComponents(candidate,error)||settings.radius>maxExtent||
       settings.height>maxExtent||glm::any(glm::greaterThan(settings.halfExtents,glm::vec3(maxExtent)))){
        if(error.empty())error="invalid navigation obstacle dimensions";
        return false;
    }
    auto pose=definition->transform;
    EntityPhysicalState physical;
    if(GetEntityState(id,physical)){
        pose.position=physical.position;
        pose.rotation=physical.rotation;
    }
    if(!m_navigation->CanCarveObstacle(pose,settings)){
        error="navigation obstacle exceeds Detour's eight tile layers";
        return false;
    }
    const auto& previous=*definition->navigationObstacle;
    if(previous.enabled==settings.enabled&&previous.cylinder==settings.cylinder&&
       previous.halfExtents==settings.halfExtents&&previous.radius==settings.radius&&
       previous.height==settings.height&&previous.updateDistance==settings.updateDistance)return true;
    m_scriptDefinitions.at(id).navigationObstacle=settings;
    if(auto* record=FindEntity(id))record->definition.navigationObstacle=settings;
    m_navigation->RequestEditedRouteRefresh(true);
    return true;
}

bool RuntimeWorld::SetNavigationLinkSettings(EntityId id,const NavigationLinkSettings& settings){
    const auto* definition=RuntimeDefinition(id);
    if(!definition||!definition->navigationLink||!m_navigation->Configuration().areas.names.count(settings.area))return false;
    SceneObject candidate;
    candidate.navigationLink=settings;
    std::string error;
    if(!ValidateNavigationComponents(candidate,error))return false;
    const auto& previous=*definition->navigationLink;
    if(previous.enabled==settings.enabled&&previous.bidirectional==settings.bidirectional&&
       previous.start==settings.start&&previous.end==settings.end&&previous.radius==settings.radius&&
       previous.area==settings.area)return true;
    m_scriptDefinitions.at(id).navigationLink=settings;
    if(auto* record=FindEntity(id))record->definition.navigationLink=settings;
    m_navigation->RequestEditedRouteRefresh(false);
    return true;
}

bool RuntimeWorld::SetNavigationAgentSettings(EntityId id,const NavigationAgentSettings& settings){auto it=m_scriptDefinitions.find(id);if(it==m_scriptDefinitions.end()||!it->second.navigationAgent)return false;SceneObject check;check.navigationAgent=settings;std::string error;if(!ValidateNavigationComponents(check,error)||!m_navigation->Configuration().profiles.count(settings.profile))return false;it->second.navigationAgent=settings;if(auto agent=m_navigation->Agent(id))agent->elapsed=1e10f;return true;}

bool RuntimeWorld::SetNavigationEnabled(EntityId id,const std::string& kind,bool enabled){auto it=m_scriptDefinitions.find(id);if(it==m_scriptDefinitions.end())return false;auto& o=it->second;if(kind=="agent"&&o.navigationAgent)o.navigationAgent->enabled=enabled;else if(kind=="obstacle"&&o.navigationObstacle)o.navigationObstacle->enabled=enabled;else if(kind=="link"&&o.navigationLink)o.navigationLink->enabled=enabled;else return false;return true;}

namespace {
bool ValidRenderAsset(ResourceManager* resources,const std::string& id,AssetType type){
 if(id.empty())return true;
 auto* a=resources&&resources->Assets()?resources->Assets()->Find(id):nullptr;
 return a&&!a->missing&&a->type==type;
}
bool ValidRenderSlot(ResourceManager* resources,const MaterialSlot& value){
 std::string error;
 if(!ValidateMaterial(ApplyMaterialOverride(MaterialDefinition{},value.overrides),error)||!ValidRenderAsset(resources,value.asset,AssetType::Material))return false;
 for(const auto& t:value.overrides.textures)if(t&&!ValidRenderAsset(resources,*t,AssetType::Texture))return false;
 return true;
}
}
void RuntimeWorld::ReleaseRenderResources(EntityId id){if(auto it=m_renderAssetDemand.find(id);it!=m_renderAssetDemand.end()){if(m_assets)for(const auto& asset:it->second)m_assets->ReleaseRef(asset);
 m_renderAssetDemand.erase(it);}}
void RuntimeWorld::ReconcileRenderResources(EntityId id){
 std::set<AssetId> demand;
 auto it=m_scriptDefinitions.find(id);
 auto* e=FindEntity(id);
 const auto* d=it==m_scriptDefinitions.end()||(e&&e->lifecycle==EntityLifecycle::Destroyed)?nullptr:&it->second;
 if(d&&d->particleEmitter&&!d->particleEmitter->textureAsset.empty())demand.insert(d->particleEmitter->textureAsset);
 if(d&&d->render){
 if(d->render->spritePlayback){
   demand.insert(d->render->spritePlayback->sheet);std::string error;
   if(auto sheet=m_assets?m_assets->GetSpriteSheet(d->render->spritePlayback->sheet,error):nullptr)demand.insert(sheet->texture);
 }
 auto textures=[&](const MaterialOverride& o){for(const auto& t:o.textures)if(t&&!t->empty())demand.insert(*t);};
 textures(d->render->instanceOverrides);
 for(const auto& v:d->render->materials){if(!v.asset.empty())demand.insert(v.asset);textures(v.overrides);}
 for(auto* map:{&d->render->sourceMaterials, &d->render->partMaterials,&d->render->runtimeMaterials})for(const auto& [key,v]:*map){if(!v.asset.empty())demand.insert(v.asset);textures(v.overrides);}
 }
 if(!m_assets)return;
 auto& previous=m_renderAssetDemand[id];
 for(const auto& a:demand)if(!previous.count(a)){m_assets->AddRef(a);
 auto* record=m_assets->Assets()->Find(a);
 if(record&&record->type==AssetType::SpriteSheet){std::string error;m_assets->GetSpriteSheet(a,error);}else if(record&&record->type==AssetType::Material)m_assets->RequestMaterial(a);else m_assets->RequestTexture(a);}
 for(const auto& a:previous)if(!demand.count(a))m_assets->ReleaseRef(a);
 previous=std::move(demand);
 if(previous.empty())m_renderAssetDemand.erase(id);
}
bool RuntimeWorld::RenderVisible(EntityId id) const{auto* d=RuntimeDefinition(id);
 return d&&d->renderVisible&&(!d->render||d->render->visible);}
bool RuntimeWorld::SetRenderVisible(EntityId id,bool entityScope,bool visible){
 if(!RuntimeDefinition(id))return false;
 auto& d=m_scriptDefinitions.at(id);
 if(!entityScope&&!d.render)return false;
 if(entityScope)d.renderVisible=visible;else d.render->visible=visible;
 if(auto* e=FindEntity(id)){e->definition.renderVisible=d.renderVisible;
 if(d.render)e->definition.render=d.render;}
 for(auto& r:m_staticRenderables)if(r.id==id&&d.render){
     r.render=*d.render;
     if(entityScope&&m_staticVisibility)
         m_staticVisibility->SetEntityVisible(std::size_t(&r-m_staticRenderables.data()),visible);
 }
 for(auto& r:m_dynamicVisuals)if(r.id==id&&d.render)r.render=*d.render;
 return true;
}
bool RuntimeWorld::SetSprite(EntityId id,const SpriteSettings& value) {
    const auto* definition=RuntimeDefinition(id);
    if(!definition||!definition->render||definition->render->shape!=SceneShape::Sprite||!ValidSprite(value))return false;
    auto& render=*m_scriptDefinitions.at(id).render;render.sprite=value;
    if(auto* entity=FindEntity(id))entity->definition.render=render;
    for(auto& visual:m_staticRenderables)if(visual.id==id)visual.render=render;
    for(auto& visual:m_dynamicVisuals)if(visual.id==id)visual.render=render;
    return true;
}
bool RuntimeWorld::SetMaterialSlot(EntityId id,unsigned slot,const MaterialSlot& value){
 if(!RuntimeDefinition(id)||!m_scriptDefinitions.at(id).render||slot>=64||!ValidRenderSlot(m_assets,value))return false;
 auto& r=*m_scriptDefinitions.at(id).render;
 if(r.materials.size()<=slot)
     r.materials.resize(slot+1);
 r.materials[slot]=value;
 if(auto* e=FindEntity(id))e->definition.render=r;
 for(auto& v:m_staticRenderables)if(v.id==id)v.render=r;
 for(auto& v:m_dynamicVisuals)if(v.id==id)v.render=r;
 ReconcileRenderResources(id);
 return true;
}
bool RuntimeWorld::SetRuntimeMaterial(EntityId id,const std::string& key,const MaterialSlot& value){
 auto* d=RuntimeDefinition(id);
 if(!d||!d->render||!ValidRenderSlot(m_assets,value))return false;
 if(key!="*"){
 if(key.size()>1&&key[0]=='#'){try{size_t n=0;
 auto index=std::stoul(key.substr(1),&n);
 if(n!=key.size()-1||index>=64||key!="#"+std::to_string(index))return false;}catch(...){return false;}}
 else{auto* parts=m_assets?m_assets->TryGetModelParts(d->render->meshAsset):nullptr;
 if(!parts||std::none_of(parts->begin(),parts->end(),[&](auto& p){return p.part==key;}))return false;}}
 auto& r=*m_scriptDefinitions.at(id).render;
 if(r.runtimeMaterials.size()>=64&&!r.runtimeMaterials.count(key))
     return false;
 r.runtimeMaterials[key]=value;
 if(auto* e=FindEntity(id))e->definition.render=r;
 for(auto& v:m_staticRenderables)if(v.id==id)v.render=r;
 for(auto& v:m_dynamicVisuals)if(v.id==id)v.render=r;
 ReconcileRenderResources(id);
 return true;
}
bool RuntimeWorld::ClearRuntimeMaterial(EntityId id,const std::string& key){
 auto* d=RuntimeDefinition(id);
 if(!d||!d->render)return false;
 auto& r=*m_scriptDefinitions.at(id).render;r.runtimeMaterials.erase(key);
 if(auto* e=FindEntity(id))e->definition.render=r;
 for(auto& v:m_staticRenderables)if(v.id==id)v.render=r;
 for(auto& v:m_dynamicVisuals)if(v.id==id)v.render=r;
 ReconcileRenderResources(id);
 return true;
}

bool RuntimeWorld::SetModelPartVisible(EntityId id,const std::string& key,bool visible){
 const auto* d=RuntimeDefinition(id);
 if(!d||!d->render||!m_assets)return false;
 auto* parts=m_assets->TryGetModelParts(d->render->meshAsset);
 if(!parts||std::none_of(parts->begin(),parts->end(),[&](auto& p){return p.part==key;}))return false;
 auto& r=*m_scriptDefinitions.at(id).render;
 auto& hidden=r.hiddenParts;hidden.erase(std::remove(hidden.begin(),hidden.end(),key),hidden.end());
 if(!visible)hidden.push_back(key);
 if(auto* e=FindEntity(id))e->definition.render=r;
 for(auto& v:m_staticRenderables)if(v.id==id)v.render=r;
 for(auto& v:m_dynamicVisuals)if(v.id==id)v.render=r;
 return true;
}

std::string RuntimeWorld::TakeSpawnState(EntityId id,uint64_t slot){auto it=spawnStates.find({id,slot});
 if(it==spawnStates.end())return "null";
 auto state=std::move(it->second);spawnStates.erase(it);
 return state;}

bool RuntimeWorld::SetAppearance(const SceneSettings& s){
 std::string error;
 if(!ValidateAppearance(s,error)||!ValidRenderAsset(m_assets,s.environmentAsset,AssetType::Environment))return false;
 // Hold only the selected runtime environment; the authored default retains its normal scene demand.
 if(m_assets&&s.environmentAsset!=m_runtimeEnvironmentAsset){if(!s.environmentAsset.empty()){m_assets->AddRef(s.environmentAsset);
 m_assets->RequestEnvironment(s.environmentAsset);}if(!m_runtimeEnvironmentAsset.empty())m_assets->ReleaseRef(m_runtimeEnvironmentAsset);
 m_runtimeEnvironmentAsset=s.environmentAsset;}
 auto baseline=m_settings.appearanceResetState;
 if(baseline.empty())baseline=EncodeAppearanceState(m_settings);
 m_settings.backgroundColor=s.backgroundColor;
 m_settings.linearRendering=s.linearRendering;
 m_settings.exposure=s.exposure;
 m_settings.environmentAsset=s.environmentAsset;
 m_settings.environmentIntensity=s.environmentIntensity;
 m_settings.environmentRotation=glm::normalize(s.environmentRotation);
 m_settings.environmentBackground=s.environmentBackground;
 m_settings.sunEnabled=s.sunEnabled;
 m_settings.sunIntensity=s.sunIntensity;
 m_settings.sunDirection=glm::normalize(s.sunDirection);
 m_settings.sunColor=s.sunColor;
 m_settings.ambientColor=s.ambientColor;
 m_settings.appearanceResetState=std::move(baseline);
 return true;
}
bool RuntimeWorld::ResetAppearance(){
 if(m_settings.appearanceResetState.empty())return true;
 auto s=m_settings;
 std::string error;
 if(!DecodeAppearanceState(m_settings.appearanceResetState,s,error)||!SetAppearance(s))return false;
 m_settings.appearanceResetState.clear();
 if(m_assets&&!m_runtimeEnvironmentAsset.empty())m_assets->ReleaseRef(m_runtimeEnvironmentAsset);
 m_runtimeEnvironmentAsset.clear();
 return true;
}

bool RuntimeWorld::SetLight(EntityId id,const SceneLightComponent& value){
 if(!RuntimeDefinition(id))return false;
 auto it=m_scriptDefinitions.find(id);if(it==m_scriptDefinitions.end()||!it->second.light)return false;
 if(!std::isfinite(value.range)||value.range<=0||!std::isfinite(value.intensity)||value.intensity<0||!std::isfinite(value.shadowPriority)||!std::isfinite(glm::length(value.color))||glm::any(glm::lessThan(value.color,glm::vec3(0)))||!std::isfinite(value.innerConeDegrees)||!std::isfinite(value.outerConeDegrees)||value.innerConeDegrees<0||value.outerConeDegrees<=0||value.outerConeDegrees>=90||value.innerConeDegrees>value.outerConeDegrees)return false;
 it->second.light=value;for(auto& light:m_staticLights)if(light.id==id)light.light=value;return true;
}

NetworkSession& RuntimeWorld::Network(){if(!m_network)m_network=std::make_unique<NetworkSession>(*this);return *m_network;}
bool RuntimeWorld::NetworkClient()const{return m_network&&m_network->Client();}
void RuntimeWorld::NetworkBeforeFixed(float dt){if(m_network)m_network->BeforeFixed(dt);}
void RuntimeWorld::NetworkAfterFixed(float dt){if(m_network)m_network->AfterFixed(dt);}
void RuntimeWorld::PumpNetwork(double now){if(m_network)m_network->Pump(now);}
