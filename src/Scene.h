#pragma once
#include "DiffuseProbe.h"
#include "Deformable.h"
#include "PlanetTerrain.h"
#include "terrain/TerrainComponent.h"
#include "Weather.h"
#include "BasicWater.h"
#include "hair/Groom.h"
#include "Classification.h"
#include "Material.h"
#include "lighting/RectAreaLight.h"
#include "Sprite.h"
#include "SpriteAnimation.h"
#include "PlanarGeometry.h"
#include "CameraLens.h"
#include "GravitySelection.h"
#include "NavigationTypes.h"
#include "AudioTypes.h"
#include "JointTypes.h"
#include "PoseComposition.h"
#include "FullBodyIK.h"
#include "Ragdoll.h"

#include <cstdint>
#include <map>
#include <optional>
#include "CharacterMotor.h"
#include "Wheel.h"
#include "Powertrain.h"
#include "particles/ParticleSettings.h"
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "CollisionShapes.h"

// Milestone 28: Judas's authored scene representation.
//
// A Scene is AUTHORED content only — what an editor or a scene file says
// the world should look like before simulation starts. It is deliberately
// not the running world: no PhysicsWorld handle, no GPU mesh handle, no
// velocity read back from an integrator, no fluid particle position, no
// thermal temperature ever lives here. RuntimeWorld (src/RuntimeWorld.h)
// instantiates a Scene into those engine systems and owns everything
// transient; stopping Play simply discards that instance and the Scene is
// untouched. See docs/ARCHITECTURE.md, "Milestone 28, Authored vs runtime
// state."
//
// This is not an entity/component framework. A SceneObject is a plain
// struct with a fixed, small set of optional component structs — exactly
// the engine capabilities that exist today, no registry, no dynamic
// component types. Script slots contain authored data only. Names here are engine
// concepts (a body, a light, a gravity region); nothing here knows that a
// particular sphere is "Planet A" or a particular box is "the plank" —
// those are scene content, authored in a scene file.

using SceneObjectId = std::uint64_t;
constexpr SceneObjectId kInvalidSceneObjectId = 0;

struct SceneTransform {
    glm::vec3 position{0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    // Applies to rendering of mesh shapes only. Collision primitives and
    // box/sphere renderables carry explicit half-extents/radii, so a
    // physics body is never silently rescaled by a visual-only value.
    glm::vec3 scale{1.0f};
};

enum class SceneShape { Box, Sphere, Compound, Mesh, ConvexHull, TriangleMesh, Sprite, Planar, Cylinder, Capsule };

// What Renderer draws for the object. Compound reuses the body
// component's geometry (there is nothing sensible to draw otherwise);
// Box/Sphere/Mesh are self-contained and need no body at all.
struct SceneRenderComponent {
    SpriteSettings sprite;
    bool visible=true;
    bool decorative=false;
    float decorativeDistance=0; // metres from camera to renderable origin; 0 is unlimited
    MaterialOverride instanceOverrides; // authored whole-renderable factors
    std::map<std::string,MaterialSlot> sourceMaterials; // exact source key, shared across matching parts
    std::map<std::string,MaterialSlot> partMaterials; // stable imported part identity
    // Runtime intent is separate from authored defaults; clear restores the authored state.
    // Keys: * (whole), #<legacy primitive slot>, or stable imported part identity.
    std::map<std::string,MaterialSlot> runtimeMaterials;
    std::vector<MaterialSlot> materials;
    std::vector<std::string> hiddenParts;
    SceneShape shape = SceneShape::Box;
    glm::vec3 halfExtents{0.5f};   // Box
    float radius = 0.5f;           // Sphere
    glm::vec3 color{0.8f};
    float alpha = 1.0f;
    float lodMultiplier=1.0f; // cooked pixel-error tolerance multiplier; 0 forces base detail
    // Compound only: colour/alpha for every child box after the first
    // (an open container drawn with an opaque base and translucent walls).
    glm::vec3 secondaryColor{0.8f};
    float secondaryAlpha = 1.0f;
    // Mesh only (Milestone 30): stable AssetIds resolved through the
    // project's AssetDatabase (src/AssetDatabase.h), never file paths — a
    // renamed or moved asset keeps its id, so the scene keeps its mesh.
    // Empty texture id draws untextured.
    std::string meshAsset;
    std::string textureAsset;
    // Generated runtime texture; stable camera object ID, never an AssetDatabase ID.
    SceneObjectId textureCamera = kInvalidSceneObjectId;
    std::optional<SpritePlayback> spritePlayback;
    // Optional rigid shadow geometry in the visual mesh's local coordinates.
    std::string shadowMeshAsset;
    bool castShadows = true;
};

enum class SceneBodyMotion { Static, Dynamic, Kinematic };

// Explicit body-local fluid interior. Membership is geometric; it never
// depends on an object name, particle velocity or body mass. The bounds
// describe a resolved cavity, not an additional collision shape.


struct SceneBodyComponent {
    bool sensor=false;
    bool enabled=true;
    unsigned collisionLayer = 0;
    CategoryMask collisionMask = kAllCategories;
    SceneBodyMotion motion = SceneBodyMotion::Static;
    SceneShape shape = SceneShape::Box;  // Cylinder/capsule use radius and halfExtents.y (straight half-length).
    glm::vec3 halfExtents{0.5f};
    float radius = 0.5f;
    std::string collisionAsset;
    std::string physicalMaterial; // shared identity; empty keeps legacy factors
    bool physicalMaterialOverride=false; // explicit instance coefficients override shared defaults
    std::vector<CompoundBox> compoundBoxes;
    float mass = 1.0f;  // Dynamic, or the mass to use on an explicit authority change.
    float friction = 0.6f;
    float restitution = 0.1f;
    glm::vec3 initialLinearVelocity{0.0f};  // World COM m/s; dynamic or prescribed velocity.
    glm::vec3 initialAngularVelocity{0.0f}; // World rad/s; zero keeps legacy content unchanged.
    // Gameplay eligibility for the existing M18 pick-up/throw interaction.
    // Milestone 29: whether the scene's fidelity policy may move this
    // entity between Full, Coarse and Dormant simulation. Default false: an
    // unmanaged entity is Full forever and the lifecycle machinery never
    // touches it, which is exactly what a small conventional game wants.
    // Explicit commands (editor debug, tests) can still transition an
    // unmanaged entity; `managed` only gates the automatic policy.
    bool managed = false;
    std::shared_ptr<const PlanarCollider> planar;
};

enum class SceneGravityKind { Radial, Uniform };
enum class SceneRegionShape { Sphere, Box };

// A bounded local gravity context, centred on the object. Radial pulls
// toward the object's position (RadicalGravity); Uniform pulls along the
// object's local -Y (FaithfulGravity when that is world -Y at 9.81 m/s^2,
// UniformGravity otherwise). Regions are registered with GravityContextMap
// in scene order, so an earlier object wins where two regions overlap.
struct SceneGravityComponent {
    SceneGravityKind kind = SceneGravityKind::Radial;
    float magnitude = 9.81f;
    SceneRegionShape regionShape = SceneRegionShape::Sphere;
    float regionRadius = 10.0f;
    glm::vec3 regionHalfExtents{5.0f};
};

enum class SceneLightKind { Point, Spot };

// A standalone dynamic light at the object's transform; a spot light
// faces the object's local -Z.
struct SceneLightComponent {
    bool enabled=true,castsShadow=false;
    float intensity=1,shadowPriority=0;
    SceneLightKind kind = SceneLightKind::Point;
    glm::vec3 color{1.0f};
    float range = 10.0f;
    float innerConeDegrees = 15.0f;
    float outerConeDegrees = 25.0f;
};

// The M16 hinged door. Uses the render component's box half-extents and
// colour; Door owns its own static physics body, so no body component.


// The M16 lever that toggles one lamp. Lamp offset is in the object's
// local frame.




// The M8/M11/M12 pilotable rigid body. Requires a dynamic box body.
// `Local`: samples the scene's gravity contexts like any other body and
// also joins pairwise celestial gravity. `Celestial`: receives only the
// point-mass fields of static celestial sources (the M26 terrain planet).


// Newtonian gravitation participant. A dynamic body joins the pairwise
// N-body set using its own mass; a static body is a point-mass source with
// this gravitational parameter acting on Celestial-gravity vehicles.
struct SceneCelestialComponent {
    float gravitationalParameter = 0.0f;  // m^3/s^2, static sources only
    // Operator thrust demonstration (M20): force applied by the P/M/N
    // keys. Zero disables it.
};

// The M26 hydrostatic gas around a celestial object; the object's
// transform is the planet frame.
struct SceneAtmosphereComponent {
    float referenceRadius = 80.0f;
    float topRadius = 110.0f;
    float referenceDensity = 0.05f;
    float polytropicExponent = 1.4f;
    float oxidizerMassFraction = 0.21f;
    float referenceTemperatureKelvin = 300.0f;
};

// The M27 combustible coating on a dynamic body.
struct SceneCombustibleComponent {
    float heatCapacityJPerK = 150.0f;
    float initialFuelMassKg = 0.12f;
    float ignitionTemperatureK = 550.0f;
    float maximumFuelRateKgPerSecond = 0.003f;
    float radiativeAreaSquareMeters = 1.5f;
    float retainedCombustionHeatFraction = 0.75f;
};

// Authored advanced water. Existing scenes retain their particle backend.
// Grid Water reuses spacing/count as cell size/domain dimensions and owns
// physical quantity independently of presentation. Both obey project policy.
struct SceneFluidVolumeComponent {
    float spacing = 0.4f;
    int countX = 30;
    int countY = 12;
    int countZ = 20;
    // Grid domain is centred on local X/Z and grows upward from the owner.
    // spacing/count are reused as cell size/domain dimensions for this backend.
    float fillHeight = 2.f;
    float density = 1000.f;
    glm::vec3 color{.035f, .30f, .38f};
    float opacity = .82f;
    // Optional brush seed in metres from the grid origin (local XZ).
    std::vector<glm::vec2> fillOutline;
    bool finiteLink=false; // exactly two adjacent X faces, no reservoir
    int finiteFaces=0; // reciprocal +X, -X, +Z, -Z
    bool ConnectedTank() const { return finiteLink || finiteFaces!=0; }
    int seaEdge=-1; // closed, or reservoir at -Z, +Z, -X, +X
    float windResponse=0; // 0 off, 1 full local weather response on exposed water
    glm::vec3 HalfExtents() const {return .5f*spacing*glm::vec3(countX,countY,countZ);}
    glm::vec3 LocalCenter() const {return {0,HalfExtents().y,0};}
};



// Where the player starts. Exactly one object may carry this.


// Perspective camera, local -Z forward and +Y up, matching existing views.
struct SceneRenderCameraComponent {
    CameraLens lens;
    CategoryMask renderMask = kAllCategories;
    bool enabled = true;
    int width = 256;
    int height = 256;
    int updateEveryFrames = 1;
    float verticalFovDegrees = 60.0f;
    float nearPlane = 0.1f;
    float farPlane = 1000.0f;
    bool shadows = true;
};

struct SceneAudioEmitterComponent : AudioSettings {
    std::string asset;
    std::optional<glm::vec3> doorway; // scene-local centre of a fixed opening
    bool enabled=true, playOnStart=true;
};
struct SceneAudioListenerComponent {
    bool enabled=true;
    // Binds the active presentation camera, independent of any controller.
    bool followActiveView=false;
};

struct SceneAudioZoneComponent {
 std::string asset;
 bool enabled=true;
 SceneRegionShape shape=SceneRegionShape::Box;
 glm::vec3 halfExtents{4};float radius=4,blendDistance=1,amount=1;
 int priority=0;
};

struct SceneUIComponent {std::string asset,name;bool enabled=true;};

struct SceneScriptSlot {
    std::uint64_t id = 1;
    std::string asset;
    bool enabled = true;
    // Bounded JSON object, not arbitrary VM state. Properties are authored.
    std::string properties = "{}";
    bool operator==(const SceneScriptSlot& b) const {
        return id==b.id && asset==b.asset && enabled==b.enabled && properties==b.properties;
    }
};

struct SceneAnimationComponent {bool enabled=true,playOnStart=true,loop=true;std::string clip;float speed=1,time=0;std::vector<AnimationLayerSettings> layers;std::vector<LimbIKSettings> limbs;std::optional<FullBodyIKSettings> fullBodyIK;};

struct SceneSocketComponent {SceneObjectId target=0;std::string joint;SceneTransform offset;bool enabled=true;};

struct SceneJointComponent {SceneObjectId bodyA=0,bodyB=0;JointSettings settings;};

struct SceneObject {
    std::optional<SceneLandscapeSettings> landscape;
    std::optional<BasicWaterSettings> basicWater;
    std::optional<JudasHair::Groom> hairGroom;
    std::optional<PlanetSettings> planet;
    // M86 profiles are ordinary authored components. Runtime interpolation,
    // storms and sampled wind belong to RuntimeWorld's WeatherSystem.
    std::optional<WeatherSettings> weather;
    std::optional<WeatherResponseSettings> weatherResponse;
    std::optional<GravitySelection> gravitySelection;
    bool renderVisible=true; // local entity scope; does not deactivate children or simulation
    std::optional<DeformableSettings> deformable;
    std::optional<NavigationSurfaceSettings> navigationSurface;
    std::optional<NavigationAgentSettings> navigationAgent;
    std::optional<NavigationObstacleSettings> navigationObstacle;
    std::optional<NavigationLinkSettings> navigationLink;
    std::optional<NavigationModifierSettings> navigationModifier;
    std::optional<CharacterMotorSettings> characterMotor;
    std::optional<WheelSettings> wheel;
    std::optional<PowertrainSettings> powertrain;
    std::optional<RagdollDefinition> ragdoll;
    std::optional<SceneJointComponent> joint;
    std::optional<SceneAnimationComponent> animation;
    std::optional<SceneSocketComponent> socket;
    std::vector<SceneScriptSlot> scripts;
    std::optional<SceneUIComponent> ui;
    CategoryMask tags = 0;
    unsigned renderLayer = 0;
    SceneObjectId id = kInvalidSceneObjectId;
    std::string name;
    std::string authoringFolder; // organization only, never a transform parent
    // Authored parent-local transform. No implied rigid constraint.
    SceneObjectId parent = 0;
    // Provenance is authored bookkeeping only; components remain ordinary.
    std::string prefabAsset; // only instance root
    SceneObjectId prefabRoot = 0, prefabSource = 0;
    std::map<SceneObjectId, SceneObjectId> prefabIds; // only root: source -> scene IDs
    std::map<std::string, std::string> prefabOverrides;
    SceneTransform transform;
    std::optional<SceneRenderComponent> render;
    std::optional<SceneRenderCameraComponent> renderCamera;
    std::optional<SceneAudioEmitterComponent> audioEmitter;
    std::optional<ParticleEmitterSettings> particleEmitter;
    bool optionalParticlePresentation=false;
    std::optional<SceneAudioListenerComponent> audioListener;
    std::optional<SceneAudioZoneComponent> audioZone;
    std::optional<SceneBodyComponent> body;
    std::optional<SceneGravityComponent> gravity;
    std::optional<SceneLightComponent> light;
    std::optional<SceneCelestialComponent> celestial;
    std::optional<SceneAtmosphereComponent> atmosphere;
    std::optional<SceneCombustibleComponent> combustible;
    std::optional<SceneFluidVolumeComponent> fluidVolume;
};

enum class SceneFidelityPolicy { None, Distance };

// Scene-wide authored settings.
// Editable inputs are separate from the last applied diffuse coefficients.
struct DiffuseBakeSetup {
    glm::vec3 centre{0,1.5f,0}, halfSize{3,1.5f,3};
    float fade=.5f;
    SceneObjectId lamp=0;
    std::vector<SceneObjectId> boxes;
    std::string lastBake;
    bool operator==(const DiffuseBakeSetup& b) const {
        return centre==b.centre && halfSize==b.halfSize && fade==b.fade &&
               lamp==b.lamp && boxes==b.boxes && lastBake==b.lastBake;
    }
};

struct SceneRoomProbe {
    std::string roomProbeAsset;
    glm::vec3 roomCentre{0,1.5f,0}, roomHalfSize{3,1.5f,3};
    float roomBlend=.5f, roomIntensity=1;

    bool DiffersFromProbe(const SceneRoomProbe& other) const {
        return roomProbeAsset != other.roomProbeAsset || roomCentre != other.roomCentre ||
               roomHalfSize != other.roomHalfSize || roomBlend != other.roomBlend ||
               roomIntensity != other.roomIntensity;
    }
};

// Keep existing scene.room* access and serialized keys for the first slot.
struct SceneSettings : SceneRoomProbe {
    std::map<std::string,std::string> authoringRecipes; // scene-owned recipes, excluded from runtime fingerprint

    bool linearRendering=false,environmentBackground=false;
    glm::vec3 backgroundColor{.08f,.09f,.11f};
    float exposure=1,environmentIntensity=1;
    glm::quat environmentRotation{1,0,0,0};
    std::string environmentAsset;
    std::optional<DiffuseBakeSetup> diffuseSetup;
    std::optional<DiffuseProbe> diffuseProbe;
    SceneRoomProbe secondRoom;
    CategoryMask mainCameraRenderMask = kAllCategories;
    std::string name;
    // M23 absolute world origin of this local scene, metres.
    glm::dvec3 worldOrigin{0.0};
    std::string appearanceResetState; // durable authored reset baseline; empty until a runtime write
    bool sunEnabled=true;
    float sunIntensity=1.0f;
    glm::vec3 sunDirection{0.4f, 0.7f, 0.35f};
    glm::vec3 sunColor{1.0f, 0.98f, 0.92f};
    glm::vec3 ambientColor{0.16f, 0.17f, 0.19f};
    // Multiplies the fluid solver's default length scales (M25 used 10x
    // for the lake). 1 is the M24 cup resolution.
    // Milestone 29: the fidelity policy this scene asks the runtime to run
    // over its managed entities. None (the default) leaves everything at
    // Full simulation. Distance is the demonstration policy: Full within
    // `fidelityFullRadius` of the focus, Coarse within `fidelityCoarseRadius`,
    // Dormant beyond (see src/FidelityPolicy.h).
    SceneFidelityPolicy fidelityPolicy = SceneFidelityPolicy::None;
    float fidelityFullRadius = 50.0f;
    float fidelityCoarseRadius = 150.0f;
    // Optional scene-local direct emitter, authored in the same chart as roomCentre.
    std::optional<RectAreaLight> rectAreaLight;
};

class Scene {
public:
    SceneSettings& Settings() { return m_settings; }
    const SceneSettings& Settings() const { return m_settings; }

    const std::vector<SceneObject>& Objects() const { return m_objects; }
    std::vector<SceneObject>& Objects() { return m_objects; }

    // Creates an empty object with a fresh, never-reused id.
    SceneObject& CreateObject(const std::string& name);
    // Inserts an object carrying an explicit id (loading, undo). Fails if
    // the id is invalid or already present.
    bool InsertObject(const SceneObject& object);
    bool DestroyObject(SceneObjectId id);
    SceneObject* Find(SceneObjectId id);
    const SceneObject* Find(SceneObjectId id) const;
    // Reorders `id` one slot earlier/later; order matters for gravity
    // region priority and is therefore authored data.
    bool MoveObject(SceneObjectId id, int delta);

    // The next id CreateObject would hand out; serialized so ids stay
    // unique across save/load even after deletions.
    SceneObjectId NextId() const { return m_nextId; }
    void SetNextId(SceneObjectId nextId);

    void Clear();

private:
    SceneSettings m_settings;
    std::vector<SceneObject> m_objects;
    SceneObjectId m_nextId = 1;
};

// Structural equality of authored state, used by tests and the editor's
// "unsaved changes" tracking. Floats compare exactly.
bool SceneObjectsEqual(const SceneObject& a, const SceneObject& b);
bool ScenesEqual(const Scene& a, const Scene& b);

// Effective bindings are resolved once per logical draw, shared by all passes.
MaterialSlot ResolveRenderMaterial(const SceneRenderComponent&,unsigned,const std::string& part,const std::string& sourceKey={});
bool ValidateAppearance(const SceneSettings&,std::string&);
std::string EncodeAppearanceState(const SceneSettings&);
bool DecodeAppearanceState(const std::string&,SceneSettings&,std::string&);
