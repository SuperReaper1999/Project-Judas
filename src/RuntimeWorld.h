#include "RuntimeTerrain.h"
#include "NavigationSystem.h"
#include <stdexcept>
#pragma once
#include "PhysicsEventDebugger.h"

#include <memory>
#include <functional>
#include <set>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "AssetDatabase.h"
#include "AtmosphereField.h"
#include "CelestialGravity.h"
#include "CombustionWorld.h"
#include "DynamicBody.h"
#include "EntityLifecycle.h"
#include "FidelityPolicy.h"
#include "GravityContextMap.h"
#include "GravityField.h"
#include "hair/GuideSimulation.h"
#include "GravityVolume.h"
#include "PhysicsWorld.h"
#include "ReferenceFrame.h"
#include "Renderer.h"
#include "Scene.h"
#include "VisualParticles.h"
#include "AudioSystem.h"
#include "ScriptSystem.h"
#include "SkeletalAnimation.h"
#include "RuntimeUI.h"
#include "LocalMultiplayer.h"

class NetworkSession;
namespace JudasLighting { struct ShadowCaster; }
namespace JudasRender { class StaticVisibility; }
class PlanetTiles;
struct PlanetView;
class SceneSession;
class RadialTerrain;
class ResourceManager;
struct PhysicalMaterial;
class WorldGraphicsState;
namespace JudasParticles {class GpuParticles;}
namespace JudasWater {class WorldSystem;}
namespace TerrainV2 {struct PreparedAsset;struct Source;}

// Milestone 28: the RUNTIME instance of a Scene.
//
// Build() walks the authored objects once and creates the engine-side
// state each component asks for — rigid bodies in PhysicsWorld, gravity
// fields and their regions in a GravityContextMap, fluid particles,
// the atmosphere field, combustion state, doors and switches, GPU meshes
// through the ResourceManager (M30) — and remembers, per object, only what the
// simulation and presentation need to reach that state again (handles,
// indices, the authored pose a static body was placed at). Everything here
// is transient: RestoreAuthoredState() puts every body back where the
// Scene said, and Destroy() (or destruction) releases it all. The Scene
// itself is read once during Build and never written — this is the
// authored/runtime boundary the editor's Play/Stop relies on.
//
// This class owns no gameplay: no player, no pilot control, no pick-up,
// no input. Project scripts own gameplay; InteractivePlay routes input and
// coordinates their execution. This world also decides no step ordering —
// see src/Simulation.h — and issues no draw calls — see
// src/WorldPresentation.h. It is the inventory of a running scene, not
// the loop that runs it.
class SaveArchive;
class RuntimeWorld {
public:
    // Project execution policy, retained across Build/Destroy; not simulation state.
    bool pointerCapture = false; // Script intent; modal UI temporarily overrides capture.
    void SetSceneControl(std::shared_ptr<SceneSession> control) { m_sceneControl=std::move(control); }
    std::shared_ptr<SceneSession> SceneControl() const { return m_sceneControl; }
    struct StaticBody {
        SceneObjectId id = kInvalidSceneObjectId;
        BodyHandle handle;
        SceneShape shape = SceneShape::Box;
        glm::vec3 position{0.0f};
        glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
        glm::vec3 halfExtents{0.5f};
        float radius = 0.5f;
    };
    struct ParticleEmitter {
        SceneObjectId id=0;SceneTransform transform;VisualParticlePool pool;
        std::shared_ptr<JudasParticles::CollisionSnapshot> collision;
        std::shared_ptr<JudasParticles::GpuParticles> gpu;
        JudasParticles::ParticleRuntimeStats runtime;
        double gpuCredit=0;
        bool gpuStarted=false,cpuPinned=false;
        unsigned gpuBurst=0;
        std::uint64_t retiredGpuDrops=0;
    };
    bool SetParticleSettings(EntityId,const ParticleEmitterSettings&);
    void UpdateVisualParticles(float dt);
    bool EmitParticleBurst(SceneObjectId id,unsigned count);
    JudasParticles::ParticleRuntimeStats GetParticleRuntimeStats(EntityId) const;
    std::vector<JudasParticles::ParticleImpact> TakeParticleImpacts(EntityId);
    const std::vector<JudasParticles::ParticleImpact>* PeekParticleImpacts(EntityId) const;
    bool AcknowledgeParticleImpacts(EntityId,std::uint64_t lastSequence);
    bool ControlParticles(EntityId,const std::string&);
    bool PrepareParticlePersistence(std::string& error) const;
    void PersistParticleImpacts(class SaveArchive&);
    bool CaptureParticleImpacts(EntityId,std::string&,std::string&) const;
    bool RestoreParticleImpacts(EntityId,const std::string&,std::string&);
    bool HasPendingParticleImpacts(EntityId) const;
    void ShutdownParticleEmitter(SceneObjectId);
    bool CanShiftParticleOrigin(glm::dvec3,std::string&) const;
    void ShiftParticleOrigin(glm::dvec3);
    std::vector<ParticleEmitter>& VisualEmitters()const{return m_particleEmitters;}
    struct AudioEmitter {
        SceneObjectId id=0;SceneTransform transform;BodyHandle staticBody;
        SceneAudioEmitterComponent settings;AudioVoiceHandle voice;
        bool wantPlay=false;std::string error;
        bool motionValid=false;glm::vec3 lastPosition{0},lastVelocity{0};
        std::optional<glm::vec3> explicitVelocity;
        float obstruction=0;
        bool routed=false,blocked=false;
        float routeMix=0;

    };
    struct AudioListener {
        SceneObjectId id=0;SceneTransform transform;BodyHandle staticBody;
        SceneAudioListenerComponent settings;
    };
    struct AudioZone {SceneObjectId id=0;SceneTransform transform;SceneAudioZoneComponent settings;};
    ProjectAudioSettings audioGroups;
    std::vector<AudioZone>& AudioZones(){return m_audioZones;}
    void BeginAudio();void EndAudio();
    void PrepareStartupAudio();
    bool PlayAudioOneShot(SceneObjectId,std::string& error,const std::string* clipOverride=nullptr);
    void ReleaseEntityAudio(SceneObjectId);
    bool SeekAudio(SceneObjectId,double seconds);
    bool SetAudioSettings(SceneObjectId,const AudioSettings&);
    bool SetAudioVelocity(SceneObjectId,std::optional<glm::vec3>);
    void ResetAudioMotion();
    std::string AudioStableIdentity(EntityId id)const{auto it=m_audioIdentities.find(id);return it==m_audioIdentities.end()?"root:"+std::to_string(id):it->second;}
    std::uint64_t AudioQueryCount()const{return m_audioQueries;}

    void UpdateAudio(const glm::mat4& activeView,float alpha=1.0f,float frameSeconds=1.f/60);
    bool PlayAudio(SceneObjectId id);bool StopAudio(SceneObjectId id);
    bool PauseAudio(SceneObjectId id);bool ResumeAudio(SceneObjectId id);
    bool SetAudioEnabled(SceneObjectId id,bool enabled);
    const std::vector<AudioEmitter>& AudioEmitters() const {return m_audioEmitters;}
    // M33: authored camera pose/configuration plus transient presentation resources.
    struct RenderCamera {
        SceneObjectId id = 0;
        SceneTransform transform;
        BodyHandle staticBody;
        SceneRenderCameraComponent settings;
        RenderTargetHandle target;
        std::string error;
        bool allocationAttempted = false,attemptedLinear=false;
        int attemptedWidth = 0, attemptedHeight = 0;
        glm::ivec2 targetSize{0};
        std::uint64_t updates = 0;
        // Portal-view runtime presentation overrides (JS setCameraProjection); not authored or saved.
        bool hasFrustum = false, hasClipPlane = false;
        glm::vec4 frustum{0};            // left, right, bottom, top at the near plane (camera space)
        glm::vec3 clipNormal{0,0,1}, clipPoint{0};   // world plane; the side the normal faces is kept
    };
    // Presentation-only resources: lazy, discarded on Stop/world destruction.
    std::vector<RenderCamera>& PresentationCameras() const { return m_renderCameras; }
    std::uint64_t NextCameraFrame() const { return m_cameraFrame++; }
    void BindCameraRenderer(Renderer& renderer) const { m_cameraRenderer = &renderer; }
    TextureHandle CameraTexture(SceneObjectId id) const;
    // Retire transient targets with their owning context current. Camera and
    // local-player state remain intact for the next presentation.
    void ReleasePresentationTargets();
    bool CaptureGraphicsState(WorldGraphicsState&, std::string& error);
    bool ReleaseWorldGraphics(Renderer&, std::string& error);
    bool RestoreGraphicsState(const WorldGraphicsState&, const GraphicsCapabilities&, std::string& error);

    // One authored renderable (mesh, box or sphere) that has no dynamic
    // body — drawn at its authored pose every frame.
    // Mesh/texture handles are NOT stored here (Milestone 31): presentation
    // resolves the render component's asset ids through Resources() every
    // frame, so an asset still loading draws as a placeholder and switches
    // to the real resource the frame it becomes Ready, and an evicted one
    // never leaves a stale handle behind.
    struct StaticRenderable {
        SceneObjectId id = kInvalidSceneObjectId;
        SceneRenderComponent render;
        glm::vec3 position{0.0f};
        glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
        glm::vec3 scale{1.0f};
    };
    // Presentation data for a dynamic body, parallel to DynamicBodies().
    struct DynamicVisual {
        SceneObjectId id = kInvalidSceneObjectId;
        std::string name;
        SceneRenderComponent render;
        bool hasRender = false;
        std::vector<CompoundBox> compoundBoxes;  // Compound render only
        glm::vec3 scale{1.0f};
        glm::vec3 initialLinearVelocity{0.0f};
    };
    struct StaticLight {
        SceneObjectId id = kInvalidSceneObjectId;
        SceneLightComponent light;
    };

    // Static Newtonian source acting on Celestial-gravity vehicles.
    struct PointMassSource {
        SceneObjectId id = kInvalidSceneObjectId;
        std::string name;
        glm::vec3 position{0.0f};
        float gravitationalParameter = 0.0f;
    };

    struct Atmosphere {
        SceneObjectId id = kInvalidSceneObjectId;
        std::string name;
        AtmosphereField field;
        ReferenceFrame frame;
        float gravitationalParameter = 0.0f;
    };
    struct Combustible {
        SceneObjectId id = kInvalidSceneObjectId;
        std::string name;
        BodyHandle handle;
        std::size_t dynamicIndex = 0;
        float sourceRadius = 0.25f;
    };


    // Milestone 30: the authored gravity regions as instantiated, kept only
    // so the debug view can draw them (GravityContextMap holds abstract
    // volumes with no geometry accessors, by design).
    struct GravityRegion {
        SceneObjectId id = kInvalidSceneObjectId;
        SceneGravityComponent component;
        glm::vec3 position{0.0f};
        glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    };

    RuntimeWorld();
    ~RuntimeWorld();
    RuntimeWorld(const RuntimeWorld&) = delete;
    RuntimeWorld& operator=(const RuntimeWorld&) = delete;

    // Instantiates `scene`. `resources` may be null for headless use (no GPU
    // resources are created). Mesh/texture assets are REQUESTED (and
    // reference-counted) here, not waited for: Build fails only when an id
    // is unknown to the asset database or of the wrong type; a file that is
    // missing or undecodable shows as a placeholder and reads Failed in the
    // resource manager. On failure nothing is left allocated and `outError`
    // says which object/component could not be realised.
    bool Build(const Scene& scene, ResourceManager* resources, std::string& outError, const ProjectClassification* categories=nullptr,const ProjectNavigation* navigation=nullptr,bool runtimeSnapshot=false);
    void ConfigureProject(const struct ProjectSettings&);
    bool AdvancedFluidsEnabled() const { return m_advancedFluids; }
    bool CreateBasicWater(EntityId,const BasicWaterSettings&);
    bool RemoveBasicWater(EntityId);
    bool SetBasicWater(EntityId,const BasicWaterSettings&);
    bool BasicWaterEnabled() const { return m_basicWaterEnabled; }
    bool WaterSwimmingEnabled() const { return m_waterSwimming; }
    std::vector<BasicWaterInstance> BasicWaters(float alpha=1) const;
    BasicWaterSample SampleWater(glm::vec3 center,glm::vec3 up,float halfHeight,float radius) const;
    JudasWater::WorldSystem* GridWater(){return m_gridWater.get();}
    const JudasWater::WorldSystem* GridWater()const{return m_gridWater.get();}
    bool BuildGridWater(const Scene&,std::string& error);
    void UpdateGridWater(float seconds);
    bool HasPlanets()const{return !m_planets.empty();}
    void PreparePlanets(Renderer&,glm::dvec3 eye,double fov,unsigned pixels,double dt)const;
    void PreparePlanets(Renderer&,const std::vector<PlanetView>&,double dt)const;
    void DrawPlanets(Renderer&)const;
    // Optional prescribed weather. Absolute doubles stay outside float physics.
    static WeatherSettings ResolveWeatherSettings(const SceneObject&,glm::dvec3 origin);
    bool RegisterWeather(const SceneObject&,std::string&);
    WeatherRuntime* RuntimeWeather(EntityId);
    const WeatherRuntime* Weather(EntityId)const;
    WeatherSample SampleWeather(glm::dvec3 absolute)const;
    void UpdateWeather(float seconds);
    void PrepareWeather(Renderer&,glm::dvec3 absoluteEye,uint64_t camera=0)const;
    bool CaptureWeather(EntityId,std::string&,std::string&);
    bool RestoreWeather(EntityId,const std::string&,std::string&,bool staged=false);
    void UpdateWeatherAudio(glm::dvec3 listener,bool valid);
    void EndWeatherAudio();
    unsigned weatherQuality=1; // visual only: off, quarter, half resolution
    struct WeatherWork {uint64_t forceQueries=0,shelterQueries=0,forces=0,thunderPlayed=0;};
    WeatherWork WeatherStats()const{return m_weatherWork;}

    const PlanetTiles* Planet(EntityId)const;
    bool ValidatePlanetTerrain(EntityId,const TerrainV2::Source&,std::string&)const;
    bool BindPlanetTerrain(EntityId,const TerrainV2::Source&,std::string&);
    void UnbindPlanetTerrain(EntityId,EntityId planet);
    bool PlanetCollision(EntityId,glm::dvec3 focus,std::string& error);
    void ClearPlanetCollision(EntityId);
    ResourceManager* Resources() const { return m_assets; }
    void Destroy();
    bool IsBuilt() const { return m_built; }

    // Puts every dynamic body back at its authored pose with its authored
    // initial velocity, re-creates the authored fluid particles, resets
    // thermal state and the emitter count. Static bodies never moved.
    void RestoreAuthoredState();

    PhysicsWorld& Physics() { return m_physics; }
    const PhysicsWorld& Physics() const { return m_physics; }
    const GravityField& Gravity() const { return m_gravityMap; }
    glm::vec3 SampleEntityGravity(EntityId,glm::vec3) const;
    bool GravitySelectionAvailable(EntityId) const;
    bool SetGravitySelection(EntityId,std::optional<GravitySelection>,std::string&);
    class EntityGravityField final:public GravityField {
        const RuntimeWorld& world;EntityId owner;
    public:
        EntityGravityField(const RuntimeWorld& w,EntityId id):world(w),owner(id){}
        glm::vec3 Sample(const glm::vec3& p)const override {return world.SampleEntityGravity(owner,p);}
    };
    EntityGravityField GravityForEntity(EntityId id)const {return EntityGravityField(*this,id);}

    std::vector<DynamicBody>& DynamicBodies() { return m_dynamicBodies; }
    const std::vector<DynamicBody>& DynamicBodies() const { return m_dynamicBodies; }
    const std::vector<DynamicVisual>& DynamicVisuals() const { return m_dynamicVisuals; }
    const std::vector<StaticBody>& StaticBodies() const { return m_staticBodies; }
    const std::vector<StaticRenderable>& StaticRenderables() const { return m_staticRenderables; }
    const JudasRender::StaticVisibility* PresentationVisibility(Renderer&) const;
    bool SetLight(EntityId,const SceneLightComponent&);
    const std::vector<StaticLight>& StaticLights() const { return m_staticLights; }
    const std::vector<GravityRegion>& GravityRegions() const { return m_gravityRegions; }

    const CelestialGravity& Celestial() const { return *m_celestial; }
    const std::vector<BodyHandle>& CelestialParticipants() const { return m_celestialParticipants; }
    const std::vector<PointMassSource>& PointMassSources() const { return m_pointMassSources; }
    const std::optional<Atmosphere>& GetAtmosphere() const { return m_atmosphere; }
    CombustionWorld& Combustion() { return m_combustion; }
    const CombustionWorld& Combustion() const { return m_combustion; }
    const std::vector<Combustible>& Combustibles() const { return m_combustibles; }


    // Shared project scripting lifecycle; gameplay policy stays in project modules.
    void StartScripts(const InputSystem* input);
    // Owner-thread startup preparation only; no physics or gameplay update.
    bool PrepareStartup(Renderer&,int width,int height,bool& ready,std::string& error);
    void SetPreparationYield(std::function<void()> callback){m_preparationYield=std::move(callback);}
    void UpdateScripts(const InputSystem* input,float dt);
    void PresentationScripts(const InputSystem* input,float dt,float alpha);
    void DispatchPhysicsEvents(const InputSystem* input,float dt);
    bool SetColliderEnabled(EntityId id,bool enabled);
    bool SetRuntimeCollisionFilter(EntityId id,unsigned layer,CategoryMask mask);
    void FixedScripts(const InputSystem* input,float dt);
    bool RestoreScriptState(const std::vector<ScriptStateRecord>& records,std::string& error,bool resume=false);
    void EndScripts(){m_scripts.reset();m_ui.reset();m_players.reset();pointerCapture=false;}
    LocalizationSession& Localization();
    NetworkSession& Network();
    NetworkSession* NetworkIfLoaded() const{return m_network.get();}
    bool NetworkClient()const;
    void NetworkBeforeFixed(float);
    void NetworkAfterFixed(float);
    void PumpNetwork(double monotonicSeconds);
    LocalPlayers& Players(){if(!m_players)m_players=std::make_unique<LocalPlayers>();return *m_players;}
    LocalPlayers* PlayersIfLoaded()const{return m_players.get();}
    RuntimeUI& UI(){if(!m_ui)m_ui=std::make_unique<RuntimeUI>(m_assets);m_ui->SetLocalization(&Localization());return *m_ui;}
    const RuntimeUI* UIIfLoaded()const{return m_ui.get();}
    void UpdateUIScripts(InputSystem* input,float dt);
    void DispatchUIEvents(const InputSystem* input,float dt);
    ScriptSystem* Scripts() const {return m_scripts.get();}
    ScriptSystem& PrepareScriptTools(); // editor/native tool opt-in; does not invoke gameplay
    struct MetadataWork {uint64_t lookups=0,indexRebuilds=0,definitionsCopied=0,scriptSlotsCopied=0,touchBodyResolutions=0;};
    MetadataWork MetadataStats()const{return m_metadataWork;}
    std::vector<SceneObject> ScriptObjects(bool scriptedOnly=false) const;
    std::vector<EntityId> ScriptChildren(EntityId parent) const;
    // Internal callback snapshots contain only slot metadata; full definitions
    // remain available to explicit world enumeration. Keys freeze authored order.
    std::vector<SceneObject> ScriptSlots() const;
    std::vector<std::pair<EntityId,uint64_t>> ScriptKeys() const;
    std::vector<EntityId> DefinitionIds() const;
    const SceneObject* RuntimeDefinition(EntityId id) const;
    bool SetRuntimeTransform(EntityId id,const SceneTransform& transform);
    // Authority changes retain the physical handle and retire the old command.
    // Input order, same failure prefix as individual dynamic transitions.
    bool MakeDynamic(const std::vector<EntityId>& ids,std::string& error);
    bool SetRuntimeMotionType(EntityId id,SceneBodyMotion motion,bool preserveVelocity,std::string& error);
    bool SetMaterialSlot(EntityId,unsigned,const MaterialSlot&);
    bool SetModelPartVisible(EntityId,const std::string&,bool);
    bool SetAppearance(const SceneSettings&);
    bool ResetAppearance();
    bool SetRenderVisible(EntityId,bool entityScope,bool visible);
    bool SetSpritePlayback(EntityId,const SpritePlayback&,std::string& error);
    const SpriteAnimationStep* SpriteAnimationObservation(EntityId) const;
    void UpdateSpriteAnimations(double dt);
    void PublishSpriteRender(EntityId);
    bool SetSprite(EntityId,const SpriteSettings&);
    bool RenderVisible(EntityId) const;
    bool SetRuntimeMaterial(EntityId,const std::string&,const MaterialSlot&);
    bool ClearRuntimeMaterial(EntityId,const std::string&);
    void ReconcileRenderResources(EntityId);
    void ReleaseRenderResources(EntityId);
    BodyHandle RuntimeBody(EntityId id) const;
    std::vector<BodyHandle> OwnedCollisionBodies(EntityId id) const;
    BodyHandle CollisionBodyNear(EntityId id,glm::vec3 point) const;
    JointHandle RuntimeJoint(EntityId owner);
    bool SetRuntimeJoint(EntityId owner,const SceneJointComponent&,bool remove,std::string& error);
    bool SetBodyMaterial(EntityId,const std::string&,const PhysicalMaterial*,std::string& error);
    CharacterMotor* RuntimeCharacter(EntityId id);
    EntityId WheelChassisEntity(const WheelSettings&)const;
    WheelInstance* RuntimeWheel(EntityId id);
    const WheelInstance* RuntimeWheel(EntityId id)const;
    bool SetWheelSettings(EntityId,const WheelSettings&);
    void UpdateWheels(float dt);
    void PublishWheels();
    void BeginVehicleStep(float dt);
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
    void AdvanceChallengerHullClock(float seconds,float nativeInterval);
    void AdvanceChallengerBonnet(float seconds,float nativeInterval);
    std::function<void()> StageChallengerHullClock(const std::function<bool()>& solve);
#endif
    bool HasVehicleMechanics() const {return !m_wheelOwners.empty()||!m_powertrainOwners.empty();}
    void SolveVehicleSubstep(const PhysicsWorld::VelocityCoupling::Substep&);
    void CompleteVehicleSubstep(const PhysicsWorld::VelocityCoupling::Substep&);
    PowertrainInstance* RuntimePowertrain(EntityId id);
    const PowertrainInstance* RuntimePowertrain(EntityId id)const;
    bool SetPowertrainSettings(EntityId,const PowertrainSettings&,std::string&);
    bool PowertrainConnectionIntact(const PowertrainConnection&);
    void UpdatePowertrains(float dt);
    void ResolvePowertrainLoads(float dt);
    void PublishPowertrains(float dt);
    void PublishPowertrainConnections();
    void UpdateCharacters(float dt,bool onlyM70=false,bool skipM70=false);
    RuntimeTerrain& LiveTerrain(){if(!m_runtimeTerrain)m_runtimeTerrain=std::make_unique<RuntimeTerrain>(*this);return *m_runtimeTerrain;}
    bool EditTilemapCell(EntityId,const std::string& layer,glm::ivec2 cell,
                         const std::string& frame,bool flipX,bool flipY,std::string& error);
    bool RuntimeTerrainBusy(EntityId id)const{auto* status=m_runtimeTerrain?m_runtimeTerrain->Status(id):nullptr;return status&&status->busy;}
    bool HasRuntimeTerrain(EntityId id)const{return m_runtimeTerrain&&m_runtimeTerrain->Has(id);}
    void DrawRuntimeTerrain(Renderer& renderer)const{if(m_runtimeTerrain)m_runtimeTerrain->Draw(renderer);}
    void AppendTerrainShadowCasters(std::vector<JudasLighting::ShadowCaster>& casters)const{
        if(m_runtimeTerrain)m_runtimeTerrain->AppendShadowCasters(casters);
    }
    bool HasRuntimeLandscapes()const{return m_runtimeTerrain&&m_runtimeTerrain->HasLandscapes();}
    void PrepareRuntimeTerrain(const std::vector<PlanetView>& views,float seconds=0,float visualBias=1)const{if(m_runtimeTerrain)m_runtimeTerrain->PrepareViews(views,m_settings.worldOrigin,seconds,visualBias);}
    void AdvanceRuntimeTerrain(){if(m_runtimeTerrain)m_runtimeTerrain->Advance();}
    bool CaptureRuntimeTerrain(EntityId id,std::string& data,std::string& error)const{data.clear();return !m_runtimeTerrain||m_runtimeTerrain->Capture(id,data,error);}
    NavigationSystem& Navigation(){return *m_navigation;}
    const NavigationSystem& Navigation()const{return *m_navigation;}
    const std::set<EntityId>& NavigationOwners()const{return m_navigationOwners;}
    bool SetNavigationEnabled(EntityId id,const std::string& kind,bool enabled);
    bool SetNavigationObstacleSettings(EntityId,const NavigationObstacleSettings&,std::string& error);
    bool SetNavigationLinkSettings(EntityId,const NavigationLinkSettings&);
    bool SetNavigationAgentSettings(EntityId id,const NavigationAgentSettings& settings);
    void UpdateNavigation(float dt){if(m_navigation&&m_hasNavigation)m_navigation->Update(*this,dt);}
    void PrepareStartupNavigation(){if(m_navigation&&m_hasNavigation)m_navigation->PrepareStartup(*this);}
    bool SetCharacterSettings(EntityId,const CharacterMotorSettings&);
    void ClearCharacters();
    struct CharacterInstance {CharacterMotor motor;SceneTransform previous;};
    struct RuntimeView {SceneTransform pose;float fov=70,nearPlane=.1f,farPlane=500;CameraLens lens;};
    int viewportWidth=0,viewportHeight=0;
    std::optional<RuntimeView> view;
    std::map<std::pair<EntityId,uint64_t>,std::string> spawnStates; // consumed once by script construction; never restore defaults
    bool SetRuntimeView(const SceneTransform& pose,float fov,float nearPlane=.1f,float farPlane=500,const CameraLens& lens={});
    struct AnimationLayer {AnimationLayerSettings settings;AnimationPlayback playback;std::vector<int> mask;SkeletalPose reference;};
    struct AnimationStep {JointTransform motion;std::vector<AnimationEventHit> events;bool overflow=false;};
    struct AnimationInstance {AnimationStep step;bool scriptAdvanced=false;EntityId owner=0;std::shared_ptr<const SkeletalAsset> asset;AnimationPlayback playback;PoseMixer mixer;SkeletalPose sourcePose,referencePose,solvedReferencePose,finalPose,previousFinalPose;std::optional<FullBodyIKRuntime> fullBodyIK;bool preparedM70=false;mutable std::vector<glm::mat4> presentedSkin,sourceSkin;std::vector<glm::mat4> skin;std::vector<AnimationLayer> layers;std::map<std::string,PoseContribution> external;std::string error;std::vector<glm::mat4> previousWorld,recentWorld;float motionDt=0;};
    AnimationInstance* RuntimeAnimation(EntityId);
    bool JointPose(EntityId,const std::string& key,const std::string& space,float alpha,SceneTransform&);
    bool SetLimbIK(EntityId,const LimbIKSettings&,bool remove,std::string&);
    bool ConfigureFullBodyIK(EntityId,const std::optional<FullBodyIKSettings>&,std::string&);
    bool SetFullBodyIKTargets(EntityId,const std::vector<FullBodyIKTarget>&,std::string&);
    void PrepareAnimationReferences(float dt);
    SkeletalPose PresentedAnimationPose(EntityId,float alpha) const;
    void UpdateSockets();
    bool SetSocket(EntityId,const SceneSocketComponent&,bool remove,std::string&);
    const std::vector<glm::mat4>* AnimationSkin(EntityId,float alpha=1) const;
    const std::vector<glm::mat4>* AnimationDrawSkin(EntityId,float alpha) const;
    void UpdateAnimations(float dt);
    void UpdateHair(float dt);
    void PrepareHair(Renderer&,float alpha,glm::vec3 eye) const;
    void DrawHair(Renderer&) const;
    void ReleaseHairGraphics();
    void AppendHairShadowCasters(std::vector<JudasLighting::ShadowCaster>&) const;
    const JudasHair::Guides* HairGuides(EntityId id) const;

    struct FractureRigidState {std::vector<EntityId> parts;std::vector<JointHandle> bonds,supports;bool initialized=false;};
    struct DeformableRecord {FractureRigidState rigid;mutable uint64_t meshTopology=0;
        // Detailed exterior topology depends on component ownership/removal,
        // not every failed (possibly redundant) structural connection.
        mutable std::vector<int> meshSections;
        DeformableInstance simulation;std::vector<DeformableTarget> targets;mutable MeshData presentation;mutable MeshHandle mesh;uint64_t revision=0;mutable uint64_t mappedRevision=~uint64_t(0);mutable float mappedAlpha=-1;};
    DeformableInstance* RuntimeDeformable(EntityId,std::string& error,bool staged=false);
    std::vector<PhysicsEventDebugger::Material> DebugDeformables()const;
    void UpdateDeformables(double dt);
    bool SampleDeformableTargets(EntityId,bool currentRigidPose=false);
    bool SampleDeformableTargets(EntityId,DeformableInstance&,std::vector<DeformableTarget>&,bool currentRigidPose);
    bool BeginDeformableStep();
    void AdvanceDeformablesSubstep(const PhysicsWorld::VelocityCoupling::Substep&);
    bool PrepareRigidFracture(EntityId,std::string&);
#if defined(JUDAS_EXPERIMENTAL_CHALLENGER)
    bool UsesSharedFractureChassis(EntityId) const;
    double SharedFractureRestHalfDepth(EntityId, unsigned part) const;
    glm::dvec3 SharedFractureMount(EntityId,const std::string&,glm::dvec3) const;
#endif
    BodyHandle DeformableAttachmentBody(const DeformableAttachment&,std::string&);
    void UpdatePanelCollisionExclusions(DeformableInstance&);
    void UpdateRigidFracture(EntityId,double);
    void PersistRigidFracture(EntityId,SaveArchive&,const std::map<EntityId,EntityId>* remap=nullptr,glm::dvec3 capturedOriginDelta={});
    void PersistFractureBundle(EntityId,SaveArchive&,bool staged=false,const std::map<EntityId,EntityId>& remap={},glm::dvec3 capturedOriginDelta={});
    EntityId FracturePartOwner(EntityId)const;
    void PrepareDeformableMechanics();
    void PrepareDeformableTerrain(EntityId);
    void DispatchDeformableEvents();
    bool LoadFracturePart(EntityId,unsigned,glm::vec3,bool impulse);
    EntityId FracturePartEntity(EntityId,unsigned,bool includeDisabled=false)const;
    void DrawDeformables(Renderer&,float alpha)const;
    void RemoveDeformable(EntityId);
    void ClearDeformables();
    bool RestoreDeformable(EntityId,const std::string&,std::string&,bool staged=false,const std::map<EntityId,EntityId>& remap={},glm::dvec3 capturedOriginDelta={});
    bool CaptureDeformable(EntityId,std::string&,std::string&);
    void SetDeformableEnabled(EntityId,bool);
    bool ResetDeformable(EntityId,std::string&);
    void InvalidateDeformableTargets(EntityId);
    bool SetFinalPose(EntityId,const SkeletalPose&,std::string& error);
    bool SetPoseContribution(EntityId,const std::string&,const PoseContribution&,std::string& error);
    void RemovePoseContribution(EntityId,const std::string&);
    bool SetAnimationLayer(EntityId,const AnimationLayerSettings&,bool remove,std::string& error);
    struct AnimationIKWork {
        AnimationInstance* instance=nullptr;
        std::vector<FullBodyIKTarget> targets;
        FullBodyIKResult result;
        std::string error;
        bool solved=false;
    };
    void ResolveAnimationPose(AnimationInstance&,float dt,bool prepareSkin=true,
                              std::vector<AnimationIKWork>* pendingIK=nullptr);
    void CompleteAnimationPose(AnimationInstance&,bool prepareSkin);
    bool AdvanceAnimation(EntityId,float seconds,std::string& error);

    struct RagdollMappedBody {int node=-1,parent=-1;EntityId entity=0;BodyHandle body;glm::vec3 offset{0},scale{1};glm::quat orientation{1,0,0,0};};
    struct RagdollInstance {std::shared_ptr<const SkeletalAsset> asset;std::vector<RagdollMappedBody> bodies;std::vector<JointHandle> joints;SceneTransform reference;glm::vec3 rootLocalPosition{0};bool physicalControlled=false,partial=false;std::vector<bool> dynamic;SceneTransform previousPresentation,currentPresentation;bool presentationReady=false;};
    bool EnterRagdoll(EntityId,std::string& error);
    bool LeaveRagdoll(EntityId,float fadeSeconds,std::string& error);
    bool SetRagdollEnabled(EntityId,bool enabled,std::string& error);
    bool SetRagdollContactEvents(EntityId,bool enabled);
    bool RagdollActive(EntityId)const;
    bool HasActiveRagdolls()const{return !m_ragdolls.empty();}
    EntityId RagdollBody(EntityId,const std::string& key)const;
    void UpdateRagdolls(float dt);
    bool ConfigurePhysicalAnimation(EntityId,const std::optional<PhysicalAnimationSettings>&,std::string&);
    const char* RecoveryStatus(EntityId, const PhysicalAnimationPlacement&);
    bool RequestPhysicalAnimation(EntityId,const PhysicalAnimationRequest&,std::string&,bool preserveBalanceRequest=false);
    void PreparePhysicalAnimations(float dt);
    PhysicalAnimationState PhysicalAnimationSnapshot(EntityId) const;
    struct BalanceRequest {BalanceTask task=BalanceTask::Stand;bool stepping=true,effort=true,motorHandoff=false;};
    struct BalanceRuntime {PhysicalBalanceController controller;std::optional<BalanceRequest> pending;bool configured=false;std::string diagnostic;std::shared_ptr<const SkeletalAsset> asset;std::vector<glm::vec3> gravityScratch;};
    bool ConfigurePhysicalBalance(EntityId,const std::optional<BalanceDefinition>&,std::string&);
    bool RequestPhysicalBalance(EntityId,const BalanceRequest&,std::string&);
    bool BuildPhysicalBalance(EntityId,PhysicalBalanceController&,std::string&);
    void CancelPhysicalBalance(EntityId);
    void PreparePhysicalBalances(float dt);
    bool SetPhysicalBalanceDiagnostics(EntityId,bool);
    void DrawPhysicalBalances(Renderer&)const;
    const BalanceRuntime* PhysicalBalanceSnapshot(EntityId)const;
    bool PhysicalBalanceOwnsJoints(EntityId)const;
    std::pair<EntityId,std::string> ArticulatedIdentity(EntityId) const;
    bool SetTransientEntity(EntityId id,bool transient,std::string& error);
    bool IsTransientEntity(EntityId id)const {const auto* e=FindEntity(id);return e&&e->transient;}

    void SynchronizeJoints();

    const SceneSettings& Settings() const { return m_settings; }
    bool RequestOrigin(glm::dvec3 absolute,std::string&);
    bool CommitOrigin();
    uint64_t OriginRevision()const{return m_originRevision;}
    const std::string& OriginError()const{return m_originError;}
    bool OriginPending()const{return m_pendingOrigin.has_value();}

    // Name of the scene object a body belongs to, or "" if unknown.
    std::string NameOfBody(BodyHandle handle) const;

    // --- Milestone 29: entity lifecycle and fidelity -------------------
    //
    // Every dynamic body is a persistent entity with a record here, in
    // slot order (parallel to DynamicBodies()). Static content is not an
    // entity in this sense: it never changes and needs no lifecycle.
    const ProjectClassification& Categories() const { return m_categories; }
    CategoryMask TagsOf(EntityId id) const;
    bool HasTag(EntityId id,unsigned tag) const {return (TagsOf(id)&CategoryBit(tag))!=0;}
    bool AddTag(EntityId id,unsigned tag);
    bool RemoveTag(EntityId id,unsigned tag);
    unsigned RenderLayerOf(EntityId id) const;
    std::vector<EntityId> QueryEntities(CategoryMask requiredTags,CategoryMask excludedTags=0,
                                      const std::vector<EntityId>* candidates=nullptr) const;
    const std::vector<EntityRecord>& Entities() const { return m_entities; }
    std::vector<EntityRecord>& MutableEntities() { m_entityIndexVersion=~0u; return m_entities; }
    const EntityRecord* FindEntity(EntityId id) const;
    EntityRecord* FindEntity(EntityId id);
    EntityId EntityIdOfBody(BodyHandle handle) const;
    // Increments whenever the set of entities/slots changes (create,
    // destroy, reconstruct) so gameplay lists keyed on handles can refresh.
    unsigned int EntityVersion() const { return m_entityVersion; }

    // Capability: a component set with no reduced representation (vehicle,
    // combustible, compound body) must stay Full while active.
    static bool EntityRequiresFull(const SceneObject& definition);

    // The lifecycle operations. Each returns false with a message when the
    // request is impossible (unknown id, destroyed entity, a Full-only
    // entity asked to reduce). Transitions preserve identity, pose and
    // both velocities; reconstruction applies no impulse and reuses the
    // entity's slot, so nothing is duplicated.
    bool SetEntityFidelity(EntityId id, SimulationFidelity fidelity, std::string* outError = nullptr);
    bool DestroyEntity(EntityId id, std::string* outError = nullptr);
    // Read-only preflight shared by persistence and the mutation entry points.
    bool ValidateEntityDestruction(EntityId id, std::string& outError) const;
    static bool ValidateEntityDefinition(const SceneObject& definition, std::string& outError);
    bool ValidateEntityCreation(const SceneObject& definition, std::string& outError) const;
    // Identity captured from authored Scene once by a successful Build.
    const std::string& BaselineFingerprint() const { return m_baselineFingerprint; }
    // Creates a persistent entity at runtime from a scene-object definition
    // (its id may be preset from a delta, else one is allocated from the
    // runtime range). `state` overrides the definition's transform/initial
    // velocity when given. Returns the invalid id on failure.
    EntityId CreateEntity(const SceneObject& definition, const EntityPhysicalState* state,
                          std::string* outError = nullptr);
    SceneTransform PresentedTransform(SceneObjectId id, const SceneTransform& fallback, float alpha) const;
    // Reuse a live definition resolved during this owner-thread call.
    SceneTransform PresentedTransform(const SceneObject& definition, float alpha) const;
    SceneTransform SimulationTransform(SceneObjectId id,const SceneTransform& fallback) const;
    struct PrefabScriptInit {SceneObjectId source=0;uint64_t slot=0;std::string properties,state="null";};
    struct PrefabSpawnOptions {std::optional<glm::vec3> velocity,angularVelocity;std::vector<PrefabScriptInit> scripts;};
    // Live provenance only. Never infer a network archetype from a name or
    // an arbitrary runtime ID, or serialize a transient session into a save.
    const AssetId* SpawnedPrefab(EntityId root) const {
        auto it=m_spawnedPrefabs.find(root);
        return it==m_spawnedPrefabs.end()?nullptr:&it->second;
    }
    EntityId SpawnPrefab(const AssetId& asset, const SceneTransform& placement, std::string& error,const PrefabSpawnOptions& options={});
    std::string TakeSpawnState(EntityId id,uint64_t slot);
    bool DestroyHierarchy(EntityId root, std::string& error);
    const std::vector<EntityRecord>& AdditionalEntities() const { return m_extraEntities; }
    EntityId AllocateRuntimeEntityId();
    void SetNextRuntimeEntityId(EntityId next);
    EntityId NextRuntimeEntityId() const { return m_nextRuntimeId; }
    // Current physical state of any non-destroyed entity, from the live
    // body when Full, from the record otherwise.
    bool GetEntityState(EntityId id, EntityPhysicalState& outState) const;
    bool SetEntityState(EntityId id, const EntityPhysicalState& state);

    // Policy: the scene's authored policy is installed by Build; a game can
    // replace it (or install none). Evaluated by EvaluateFidelityPolicy for
    // managed, unforced, unpinned entities. `pinned` are entities gameplay
    // needs Full this step (held, supporting the player).
    void SetFidelityPolicy(std::unique_ptr<FidelityPolicy> policy);
    const FidelityPolicy* GetFidelityPolicy() const { return m_policy.get(); }
    void EvaluateFidelityPolicy(const FidelityPolicyContext& context, const std::vector<EntityId>& pinned);
    // Debug override (editor): forces one entity to a fidelity until cleared.
    bool ForceEntityFidelity(EntityId id, std::optional<SimulationFidelity> fidelity, std::string* outError = nullptr);

    struct LifecycleCounts {
        std::size_t full = 0, coarse = 0, dormant = 0, destroyed = 0;
        std::size_t physicsBodies = 0;       // every live PhysicsWorld body
        std::size_t dynamicPhysicsBodies = 0;
        unsigned int transitionsThisStep = 0;
    };
    LifecycleCounts CountLifecycle() const;
    double SimulationTimeSeconds() const { return m_simulationTime; }
    void AdvanceSimulationTime(double seconds) { m_simulationTime += seconds; }

    // Doors/switches by scene object id, for persisted interactable state.

// M59 registration seam uses the same component constructor as Build.
    bool StageRegionObject(const SceneObject& worldObject,const SceneObject& localObject,std::string&,const std::string& stableIdentity="",TerrainV2::PreparedAsset* terrain=nullptr);
    void PublishRegion(const std::vector<EntityId>& ids);
    bool RestoreRegionObject(EntityId,const SceneTransform&,const EntityPhysicalState&,const std::vector<ScriptStateRecord>&,std::string&,bool);
    bool RegionVisualReady(const std::vector<EntityId>& ids) const;
    void HideRegion(const std::vector<EntityId>& ids);
    void BindRegionCameraReference(EntityId id,EntityId target);
    void RemoveRegionObject(EntityId id);
    void EndRegionScripts(const std::vector<EntityId>& ids);
    bool IsPublished(EntityId id) const { return !m_regionPending.count(id); }
    void RebuildRegionGravity(const std::map<EntityId,std::string>& order);
    void SetCompositionFingerprint(const std::string& hash) { m_baselineFingerprint=hash;m_composed=true; }
    bool IsComposed() const { return m_composed; }
private:
    bool ChangeMotion(EntityId,SceneBodyMotion,bool,std::string&,std::vector<EntityId>*);
    void CompactPromotions(std::vector<EntityId>&);
    SceneTransform ResolveTransform(SceneObjectId,const SceneTransform&,float alpha,bool remotePresentation,
                                    const SceneObject* definition = nullptr) const;
    bool SetRuntimePlacement(EntityId,const SceneTransform&,bool includePrivate);
    friend class WorldPersistence;
    friend class RuntimeTerrain;
    friend class TerrainV2::Runtime;
    std::function<void()> m_preparationYield;
    bool m_restoreConstruction=false;
    bool m_composed=false;
    std::set<EntityId> m_regionPending;
    // Native commands wait with disabled private actors until the region's
    // existing publication boundary. Retained state replaces initial intent.
    std::map<EntityId,std::string> m_regionKinematicCommands;
    std::map<EntityId,std::vector<AssetId>> m_regionAssets;
    std::shared_ptr<SceneSession> m_sceneControl;
    std::map<unsigned,EntityId> m_touchEntityHistory;
    std::map<unsigned,std::pair<EntityId,std::string>> m_touchArticulationHistory;
    // Creates the PhysicsWorld body for a record's definition at `state`,
    // binds it to the record's slot, and refreshes the slot's visual.
    bool InstantiateEntityBody(EntityRecord& record, const EntityPhysicalState& state, std::string* outError);
    void ReleaseEntityBody(EntityRecord& record);
    bool AppendEntitySlot(const SceneObject& definition, bool authored, const EntityPhysicalState& state,
                          SimulationFidelity fidelity, std::string* outError);
    // Requests and references the render component's assets; false with a
    // message when an id cannot be resolved by the asset database.
    bool RequestVisualAssets(const SceneObject& o, std::string* outError);
    bool ValidateVisualAssets(const SceneObject& o, std::string& outError) const;
    void RebuildCelestialParticipants();

    struct EntityCategories {
        CategoryMask tags = 0, authoredTags = 0;
        unsigned renderLayer = 0;
        bool staticPose = false;
        BodyHandle body;
    };
    ProjectClassification m_categories;
    std::unique_ptr<RuntimeTerrain> m_runtimeTerrain;
    std::unique_ptr<NavigationSystem> m_navigation;
    std::unique_ptr<JudasWater::WorldSystem> m_gridWater;
    bool m_advancedFluids=false, m_basicWaterEnabled=true, m_waterSwimming=true;
    std::set<EntityId> m_basicWaterOwners;
    std::map<EntityId,EntityCategories> m_entityCategories;
    bool m_built = false;
    PhysicsWorld m_physics;
    bool AppendSceneObjects(const Scene& scene, bool authored, const FidelityPolicyContext& context,
                            std::string& error, TerrainV2::PreparedAsset* terrain=nullptr,
                            std::map<SceneObjectId, TerrainV2::PreparedAsset>* restored=nullptr);
    Scene m_hierarchy; // local authored transforms, allocated only for parented scenes/spawns
    bool m_hasPlanarPhysics=false;
    bool m_hasScripts=false,m_hasNavigation=false;
    std::set<EntityId> m_animationOwners,m_deformableOwners;
    std::map<EntityId,DeformableRecord> m_deformables;
    std::map<EntityId,CharacterInstance> m_characters;
    std::map<EntityId,WheelInstance> m_wheels;
    std::set<EntityId> m_wheelOwners,m_wheelParticipants;
    void RefreshWheelParticipants();
    void PrepareWheelInterval(float dt);
    void SolveWheelInterval();
    void FinishWheelInterval();
    std::vector<EntityId> m_vehicleWheels;
    double m_vehicleClock=0,m_vehicleNext=0;
    float m_vehicleStep=0,m_vehicleInterval=0;
    bool m_vehicleIntervalOpen=false;
    std::map<EntityId,PowertrainInstance> m_powertrains;
    std::set<EntityId> m_powertrainOwners,m_powertrainParticipants;
    void RefreshPowertrainParticipants();
    void StepPowertrains(float dt,bool sources);
    std::map<EntityId,AnimationInstance> m_animationInstances;
    std::map<EntityId,RagdollInstance> m_ragdolls;
    std::map<EntityId,BalanceRuntime> m_balances;
    const char* CheckMotorReturn(EntityId, const PhysicalAnimationPlacement&, glm::vec3 start,
                                 const CharacterMotorSettings&, PhysicsQueryFilter, std::string& error, bool checkSupport);
    std::map<EntityId,PhysicalAnimationState> m_physicalAnimations;
    struct RagdollReturn {float elapsed=0,duration=0;};
    std::map<EntityId,RagdollReturn> m_ragdollReturns;
    std::set<EntityId> m_ragdollAutostarted;
    std::set<EntityId> m_jointOwners,m_jointParticipants;
    std::map<EntityId,JointHandle> m_runtimeJoints;
    std::unique_ptr<ScriptSystem> m_scripts;
    std::unique_ptr<RuntimeUI> m_ui;
    std::unique_ptr<NetworkSession> m_network;
    std::unique_ptr<LocalPlayers> m_players;
    std::unique_ptr<LocalizationSession> m_localization;
    std::map<EntityId,SceneObject> m_scriptDefinitions;
    std::set<EntityId> m_navigationOwners;
    std::set<EntityId> m_characterOwners;
    std::set<EntityId> m_scriptOwners; // Ordered membership; inert scenery is not copied into callback phases.
    std::vector<EntityRecord> m_extraEntities; // normal non-dynamic runtime components
    // Store positions rather than pointers: vector growth never aliases stale records.
    mutable MetadataWork m_metadataWork;
    void RefreshEntityIndex() const;
    mutable std::map<EntityId,std::pair<bool,size_t>> m_entityIndex;
    mutable unsigned m_entityIndexVersion=~0u;
    mutable size_t m_entityIndexMainSize=~size_t(0),m_entityIndexExtraSize=~size_t(0);
    SceneSettings m_settings;
    std::optional<glm::dvec3> m_pendingOrigin;
    uint64_t m_originRevision=0;
    std::string m_originError;
    bool CanChangeOrigin(glm::dvec3,std::string&)const;
    std::string m_baselineFingerprint;
    std::map<EntityId,std::unique_ptr<PlanetTiles>> m_planets;
    struct WeatherThunder {double due=0;glm::dvec3 position{0};double energy=1;};
    struct WeatherInstance {
        std::unique_ptr<WeatherRuntime> runtime;glm::dvec3 ownerAbsolute{0};
        glm::quat ownerRotation{1,0,0,0};glm::vec3 ownerScale{1};
        uint64_t observedLightning=0;std::vector<WeatherThunder> thunder;
    };
    std::map<EntityId,WeatherInstance> m_weather;
    std::set<EntityId> m_weatherResponses;
    struct WeatherShelterCache {WeatherShelterGrid grid;unsigned cursor=0;};
    mutable WeatherShelterCache m_weatherShelter;
    mutable WeatherWork m_weatherWork;
    mutable glm::dvec3 m_weatherListener{0};
    AudioClipHandle m_weatherThunderClip;
    struct WeatherVoice {AudioVoiceHandle voice;glm::dvec3 absolute{0};};
    std::vector<WeatherVoice> m_weatherVoices;

    ResourceManager* m_assets = nullptr;

    const GravityField* SelectedGravitySource(EntityId) const;
    std::vector<std::unique_ptr<GravityField>> m_gravityFields;
    std::vector<std::unique_ptr<GravityVolume>> m_gravityVolumes;
    GravityContextMap m_gravityMap;
    std::vector<GravityRegion> m_gravityRegions;

    std::set<EntityId> m_spriteAnimationOwners;
    std::map<EntityId,SpriteAnimationStep> m_spriteSteps;
    std::vector<StaticBody> m_staticBodies;
    std::vector<StaticRenderable> m_staticRenderables;
    mutable std::unique_ptr<JudasRender::StaticVisibility> m_staticVisibility;
    void ExcludeFromStaticVisibility(const StaticRenderable&);
    AudioSystem* m_audioSystem=nullptr;
    std::map<EntityId,std::string> m_audioIdentities;
    struct AudioResume {double time=0;AudioPlaybackState state=AudioPlaybackState::Stopped;bool requested=false,seekSubmitted=false;float groupGain=1;uint64_t fadeFrames=0;};
    std::map<EntityId,AudioResume> m_audioResume;
    std::vector<std::pair<EntityId,AudioVoiceHandle>> m_audioOneShots;
    bool m_audioRunning=false;
    mutable std::vector<ParticleEmitter> m_particleEmitters;
    std::vector<AudioEmitter> m_audioEmitters;
    std::optional<AudioListener> m_audioListener;
    std::vector<AudioZone> m_audioZones;
    bool m_listenerMotionValid=false;glm::vec3 m_lastListenerPosition{0};
    float m_audioQueryClock=0;std::size_t m_audioQueryCursor=0;
    std::uint64_t m_audioQueries=0;

    mutable std::vector<RenderCamera> m_renderCameras;
    mutable Renderer* m_cameraRenderer = nullptr;
    struct HairInstance {
        JudasHair::Guides simulation;
        MeshHandle mesh;
        JudasHair::Frame rendered;
        float alpha = -1;
        unsigned density = 0;
        uint64_t geometryRevision = 0;
        VisualBounds bounds;
        bool dirty = true;
    };
    mutable std::map<EntityId, HairInstance> m_hair;
    mutable std::vector<MeshVertex> m_hairVertices;
    mutable Renderer* m_hairRenderer = nullptr;
    mutable MaterialHandle m_hairMaterial;
    void RemoveHair(EntityId);
    void ShiftHair(glm::dvec3);

    mutable std::uint64_t m_cameraFrame = 0;
    std::vector<DynamicBody> m_dynamicBodies;
    std::vector<DynamicVisual> m_dynamicVisuals;
    std::vector<StaticLight> m_staticLights;

    std::unique_ptr<CelestialGravity> m_celestial;
    std::vector<BodyHandle> m_celestialParticipants;
    std::vector<PointMassSource> m_pointMassSources;
    std::optional<Atmosphere> m_atmosphere;
    CombustionWorld m_combustion;
    std::vector<Combustible> m_combustibles;


    std::map<EntityId,std::set<AssetId>> m_renderAssetDemand;
    AssetId m_runtimeEnvironmentAsset;
    std::vector<AssetId> m_referencedAssets;  // released on Destroy

    std::vector<EntityRecord> m_entities;
    std::unique_ptr<FidelityPolicy> m_policy;
    std::map<EntityId,AssetId> m_spawnedPrefabs;
    EntityId m_nextRuntimeId = kRuntimeEntityIdBase;
    unsigned int m_entityVersion = 0;
    unsigned int m_transitionsThisStep = 0;
    double m_simulationTime = 0.0;
};
