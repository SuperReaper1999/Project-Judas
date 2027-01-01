#include "NetworkSession.h"
#include "CameraProjection.h"
#include "PerformanceProfiler.h"
#include "WorldPresentation.h"
#include "planet/PlanetGeography.h"

#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <deque>
#include <optional>
#include <tuple>
#include <unordered_map>

#include "CelestialGravity.h"
#include "FirePresentation.h"
#include "fluid/GameWaterRuntime.h"
#include "fluid/WaterOutline.h"
#include "LightTransforms.h"
#include "RadialTerrain.h"
#include "ResourceManager.h"
#include "Renderer.h"
#include "RuntimeWorld.h"
#include "Scene.h"
#include "ShadowTransforms.h"
#include "PlanetTerrain.h"
#include "lighting/ShadowSystem.h"
#include "render/PresentedObjects.h"
#include "render/StaticVisibility.h"

void BindRoomProbes(Renderer& renderer, ResourceManager* resources, const SceneSettings& settings) {
    if (!resources) return;
    auto bind = [&](unsigned slot, const SceneRoomProbe& probe) {
        if (probe.roomProbeAsset.empty()) return;
        resources->RequestEnvironment(probe.roomProbeAsset);
        renderer.SetRoomProbe(resources->TryGetEnvironment(probe.roomProbeAsset), probe.roomCentre,
                              probe.roomHalfSize, probe.roomBlend, probe.roomIntensity, slot);
    };
    bind(0, settings);
    bind(1, settings.secondRoom);
}

namespace {
VisualBounds StaticBounds(const RuntimeWorld& world, Renderer& renderer,
                          const RuntimeWorld::StaticRenderable& object,
                          JudasRender::StaticVisibility::Presentation& presentation) {
    const auto& render = object.render;
    const auto* def = world.RuntimeDefinition(object.id);
    // StaticRenderable also includes followers, physical owners and other
    // varying poses. Never freeze those at a presentation sample.
    if (!def || def->parent || def->body || def->characterMotor || def->wheel ||
        def->socket || def->animation || def->ragdoll || def->deformable ||
        def->landscape || def->planet || world.HasRuntimeTerrain(object.id) ||
        render.textureCamera || !render.shadowMeshAsset.empty())
        return {};
    VisualBounds local;
    const auto pose = world.PresentedTransform(object.id, {object.position, object.rotation, object.scale}, 1);
    presentation = {pose, world.RenderLayerOf(object.id), def->renderVisible, {}};
    auto scale = pose.scale;
    if (render.shape == SceneShape::Box) {
        local = {glm::vec3(-.5f), glm::vec3(.5f)};
        scale = render.halfExtents * scale * 2.f;
    } else if (render.shape == SceneShape::Sphere) {
        local = {glm::vec3(-1), glm::vec3(1)};
        scale *= render.radius;
    } else if (render.shape == SceneShape::Mesh && world.Resources()) {
        presentation.mesh = world.Resources()->TryGetMesh(render.meshAsset);
        local = renderer.RigidMeshBounds(presentation.mesh);
    } else return {};
    return TransformBounds(local, glm::translate(glm::mat4(1), pose.position) *
                           glm::mat4_cast(pose.rotation) * glm::scale(glm::mat4(1), scale));
}
} // namespace

const JudasRender::StaticVisibility* RuntimeWorld::PresentationVisibility(Renderer& renderer) const {
    // Leave small worlds, remote interpolation and streaming demand unchanged.
    const auto size = m_staticRenderables.size();
    const auto* session = NetworkIfLoaded();
    if (size < JudasRender::StaticVisibility::kMinimumOwners || !renderer.CullingEnabled() ||
        (session && session->Active()) ||
        (m_assets && m_assets->VisualStreaming())) return nullptr;
    const auto* option = std::getenv("JUDAS_STATIC_VISIBILITY");
    if (option && std::strcmp(option, "0") == 0) return nullptr;
    const auto resources = renderer.MeshBoundsRevision();
    if (!m_staticVisibility || !m_staticVisibility->Matches(size, OriginRevision(), resources)) {
        // Startup presents a hidden frame for every upload batch. Wait for
        // residency before indexing, never build a tree of placeholders.
        if (m_assets && m_assets->HasPendingLoads()) return nullptr;
        JUDAS_PROFILE_SCOPE("Static visibility build");
        auto index = std::make_unique<JudasRender::StaticVisibility>(size, OriginRevision(), resources);
        for (std::size_t i = 0; i < size; ++i) {
            JudasRender::StaticVisibility::Presentation presentation;
            const auto bounds = StaticBounds(*this, renderer, m_staticRenderables[i], presentation);
            index->Add(unsigned(i), bounds, presentation);
        }
        m_staticVisibility = std::move(index);
    }
    return m_staticVisibility.get();
}

std::vector<MaterialBinding> BuildRenderMaterialBindings(ResourceManager* resources,const SceneRenderComponent& render,const std::vector<MeshPrimitive>* derivedParts) {
    // An absent binding already inherits the mesh primitive's source
    // material. Avoid allocating a default record for every primitive.
    if (render.materials.empty() && render.sourceMaterials.empty() && render.partMaterials.empty() &&
        render.runtimeMaterials.empty() && MaterialOverrideEmpty(render.instanceOverrides))
        return {};
    const auto* parts=derivedParts?derivedParts:resources?resources->TryGetModelParts(render.meshAsset):nullptr;
    const size_t count=parts&&!parts->empty()?parts->size():1;
    std::vector<MaterialBinding> bindings;bindings.reserve(count);
    for(size_t i=0;i<count;++i){
        const auto* part=parts && !parts->empty()?&(*parts)[i]:nullptr;
        static const std::string empty;
        auto slot=ResolveRenderMaterial(render,unsigned(i),part?part->part:empty,part?part->sourceMaterialKey:empty);
        if(resources&&!slot.asset.empty())resources->RequestMaterial(slot.asset);
        MaterialBinding binding{resources?resources->TryGetMaterial(slot.asset):MaterialHandle{},slot.overrides,!slot.asset.empty(),resources&&resources->StateOf(slot.asset)==ResourceState::Failed};
        for(unsigned map=0;map<5;++map)if(slot.overrides.textures[map]){
            const auto& asset=*slot.overrides.textures[map];
            if(asset.empty())binding.textureOverrides[map]=true;
            else if(resources){
                resources->RequestTexture(asset);
                binding.textures[map]=resources->TryGetTexture(asset);
                binding.textureOverrides[map]=binding.textures[map].IsValid();
            }
        }
        bindings.push_back(std::move(binding));
    }
    return bindings;
}

namespace {
// Milestone 15 directional shadow frustum.
constexpr float kDirShadowHalfExtent = 25.0f;
constexpr float kDirShadowDistance = 40.0f;

// Milestone 31: a mesh render resolves its assets through the resource
// manager every frame. Not Ready yet -> a neutral grey placeholder box of
// the object's scale; Failed -> the same box in magenta, so a broken
// asset is visible and never mistaken for a loaded one.
const glm::vec3 kLoadingPlaceholderColor(0.55f, 0.55f, 0.58f);
const glm::vec3 kFailedPlaceholderColor(0.95f, 0.15f, 0.85f);

struct ShadowMeshBindings {
    MeshHandle mesh;
    std::vector<MaterialBinding> bindings;
    std::uint64_t resourceRevision = 0;
    std::optional<VisualBounds> demandBounds;
    const std::vector<MaterialBinding>* shared = nullptr;
};

// Common scene instances of one mesh can share ready bindings for their
// identical slots. Detect exact authored equivalence without serializing;
// runtime overrides and named part overrides retain the per-object path.
struct SharedMeshBindings {
    const std::vector<MaterialSlot>& slots;
    MeshHandle mesh;
    std::uint64_t revision;
    std::vector<MaterialBinding> bindings;
};
struct MeshPreparation {
    std::vector<ShadowMeshBindings> objects;
    std::unordered_map<unsigned, std::deque<SharedMeshBindings>> shared;
};

auto OverrideFields(const MaterialOverride& a) {
    return std::tie(a.baseColor,a.metallic,a.roughness,a.emissiveIntensity,a.emissive,
                    a.uvScale,a.uvOffset,a.alpha,a.alphaCutoff,a.normalStrength,
                    a.occlusionStrength,a.doubleSided,a.textures);
}
bool EqualSlots(const std::vector<MaterialSlot>& a, const std::vector<MaterialSlot>& b) {
    return a.size()==b.size()&&std::equal(a.begin(),a.end(),b.begin(),[](const auto& lhs,const auto& rhs){
        return lhs.useSource==rhs.useSource&&lhs.asset==rhs.asset&&
               OverrideFields(lhs.overrides)==OverrideFields(rhs.overrides);
    });
}

bool ShadowBindingsReady(const std::vector<MaterialBinding>& bindings) {
    return std::all_of(bindings.begin(), bindings.end(), [](const MaterialBinding& binding) {
        if (binding.explicitAsset && !binding.handle.IsValid()) return false;
        for (unsigned map = 0; map < binding.textures.size(); ++map)
            if (binding.overrides.textures[map] && !binding.overrides.textures[map]->empty() &&
                !binding.textures[map].IsValid()) return false;
        return true;
    });
}

// The primary Render component and particles/fire/haze are distinct visual
// components. An entity gate affects all of them; the primary gate affects only
// its own geometry, leaving the other components' existing settings intact.
bool EntityRenderVisible(const RuntimeWorld& world,EntityId id){
    const auto* definition=world.RuntimeDefinition(id);return definition&&definition->renderVisible;
}

void DrawMeshOrPlaceholder(Renderer& r, ResourceManager* resources, const SceneRenderComponent& render,
                           const glm::vec3& position, const glm::quat& rotation, const glm::vec3& scale, float alpha, TextureHandle generated = {}, const std::vector<glm::mat4>* skin = nullptr,
                           ShadowMeshBindings* prepared = nullptr, MeshPreparation* preparation = nullptr,
                           MeshHandle hint = {}) {
    r.SetMeshLodMultiplier(render.lodMultiplier);
    if (r.IsShadowPass() && !render.castShadows) return;
    // A rigid proxy owns its own submeshes. Visual slots, bone palettes and
    // hidden part indices cannot be transferred to unrelated topology.
    if (r.IsShadowPass() && resources && !render.shadowMeshAsset.empty() &&
        render.shadowMeshAsset != render.meshAsset && (!skin || skin->empty()) &&
        render.hiddenParts.empty() && alpha * render.alpha == 1.0f && r.AcceptsCurrentLayer()) {
        if (resources->VisualStreaming()) resources->DemandVisual(render.shadowMeshAsset);
        const auto proxy = resources->TryGetMesh(render.shadowMeshAsset);
        if (proxy.IsValid()) {
            r.DrawMeshBound(proxy, position, rotation, scale, {}, render.color, 1.0f,
                            nullptr, nullptr, {});
            return;
        }
    }
    if(resources&&resources->VisualStreaming()&&r.AcceptsCurrentLayer()){
        // The cooked demand bound and sampled transform belong to the view's
        // presentation sample. Each cascade still tests its own frustum.
        const auto bounds = [&] {
            if (prepared && prepared->demandBounds) return *prepared->demandBounds;
            const auto matrix = glm::translate(glm::mat4(1),position) *
                                glm::mat4_cast(rotation) * glm::scale(glm::mat4(1),scale);
            auto sampled = TransformBounds(resources->VisualMeshBounds(render.meshAsset),matrix);
            if (prepared) prepared->demandBounds = sampled;
            return sampled;
        }();
        if(!r.IsVisible(bounds))return;
        resources->DemandVisual(render.meshAsset);resources->DemandVisual(render.textureAsset);
    }
    const auto draw = [&](MeshHandle mesh, const std::vector<MaterialBinding>& bindings, bool stable = false) {
        const TextureHandle texture = render.textureCamera ? generated : (resources ? resources->TryGetTexture(render.textureAsset) : TextureHandle{});
        r.DrawMeshBound(mesh, position, rotation, scale, texture, render.color, alpha*render.alpha,
                        skin,&render.hiddenParts,bindings,stable);
    };
    if (prepared && prepared->mesh.IsValid()) {
        // Visit the resource every chart and reuse only the same ready generation.
        const MeshHandle mesh = resources->TryGetMesh(render.meshAsset, prepared->mesh);
        if (mesh.id == prepared->mesh.id && mesh.generation == prepared->mesh.generation &&
            prepared->resourceRevision == r.ShadowResourceRevision()) {
            draw(mesh,prepared->shared?*prepared->shared:prepared->bindings,prepared->shared!=nullptr);
            return;
        }
        prepared->mesh = {};
        prepared->bindings.clear();
        prepared->shared = nullptr;
    }
    const MeshHandle mesh = resources ? resources->TryGetMesh(render.meshAsset, hint) : MeshHandle{};
    std::deque<SharedMeshBindings>* group = nullptr;
    const auto revision = r.ShadowResourceRevision();
    if(prepared&&preparation&&mesh.IsValid()&&!render.materials.empty()&&
       render.runtimeMaterials.empty()&&render.sourceMaterials.empty() && render.partMaterials.empty()&&MaterialOverrideEmpty(render.instanceOverrides)){
        group=&preparation->shared[mesh.id];
        for(const auto& entry:*group){
            if(entry.mesh.generation!=mesh.generation||entry.revision!=revision||!EqualSlots(entry.slots,render.materials))
                continue;
            prepared->mesh=mesh;
            prepared->resourceRevision=revision;
            prepared->shared=&entry.bindings;
            draw(mesh,entry.bindings,true);
            return;
        }
    }
    auto bindings = BuildRenderMaterialBindings(resources, render);
    if (mesh.IsValid()) {
        if (prepared && ShadowBindingsReady(bindings)) {
            prepared->mesh = mesh;
            prepared->resourceRevision = r.ShadowResourceRevision();
            if(group&&group->size()<8){
                group->push_back({render.materials,mesh,prepared->resourceRevision,std::move(bindings)});
                prepared->shared=&group->back().bindings;
                draw(mesh,*prepared->shared,true);
                return;
            }
            prepared->bindings = std::move(bindings);
            draw(mesh,prepared->bindings);
        } else {
            draw(mesh,bindings);
        }
        return;
    }
    if (!resources) return;  // headless: nothing to draw
    r.SetMaterialBindings(bindings);
    const bool failed = resources->StateOf(render.meshAsset) == ResourceState::Failed;
    r.DrawBox(position, rotation, scale * 0.5f, failed ? kFailedPlaceholderColor : kLoadingPlaceholderColor, alpha);
}

void DrawCompoundChild(Renderer& renderer,ResourceManager* resources,const CompoundBox& child,glm::vec3 position,glm::quat rotation,glm::vec3 color,float alpha=1){
 position+=rotation*child.localCenter;rotation=glm::normalize(rotation*child.rotation);
 if(child.type==ShapeType::Box)renderer.DrawBox(position,rotation,child.halfExtents,color,alpha);
 else if(child.type==ShapeType::Sphere)renderer.DrawSphereTransformed(position,rotation,glm::vec3(1),child.radius,color,alpha,TextureHandle{});
 else if(AxialShape(child.type))renderer.DrawAxialPart(position,rotation,child.radius,child.halfExtents.y,child.type==ShapeType::Capsule,color,alpha);
 else if(child.type==ShapeType::ConvexHull&&resources){auto mesh=resources->TryGetCollisionMesh(child.assetId);if(mesh.IsValid())renderer.DrawMesh(mesh,position,rotation,glm::vec3(1),TextureHandle{},color,alpha);}
}

void DrawRenderable(Renderer& r, ResourceManager* resources, const SceneRenderComponent& render,
                    const glm::vec3& position, const glm::quat& rotation, const glm::vec3& scale, float alpha, TextureHandle generated = {},const std::vector<glm::mat4>* skin = nullptr, SceneObjectId identity = 0,
                    ShadowMeshBindings* prepared = nullptr, MeshPreparation* preparation = nullptr,
                    MeshHandle hint = {}) {
    if(!render.visible)return;
    r.SetPrimitiveIdentity(identity);
    struct ResetDetail {
        Renderer& renderer;
        ~ResetDetail(){renderer.SetPrimitiveIdentity(0);renderer.SetMeshLodMultiplier(1);}
    } resetDetail{r};
    r.SetMeshLodMultiplier(render.lodMultiplier);
    if(render.shape!=SceneShape::Mesh)r.SetMaterialBindings(BuildRenderMaterialBindings(resources,render));
    switch (render.shape) {
        case SceneShape::Cylinder: case SceneShape::Capsule: case SceneShape::Planar: return; // collider-only, never a renderer
        case SceneShape::Sprite: {
            TextureHandle texture;
            auto sprite=render.sprite;auto image=render.textureAsset;std::string error;
            if(render.spritePlayback&&resources){
                if(auto sheet=resources->GetSpriteSheet(render.spritePlayback->sheet,error)){
                    if(SampleSpriteFrame(*sheet,*render.spritePlayback,sprite,error))image=sheet->texture;
                }
            }
            auto color=glm::vec4(render.color,alpha*render.alpha)*sprite.tint;
            if(!error.empty()&&error!="loading")color=glm::vec4(kFailedPlaceholderColor,color.a);
            if(resources&&!image.empty()) {
                resources->RequestTexture(image);
                texture=resources->TryGetTexture(image);
                if(!texture.IsValid())color=glm::vec4(resources->StateOf(image)==ResourceState::Failed?kFailedPlaceholderColor:kLoadingPlaceholderColor,color.a);
            }
            r.QueueSprite(sprite,position,rotation,scale,texture,color,identity);
            break;
        }
        case SceneShape::Box:
            r.DrawBox(position, rotation, render.halfExtents*scale, render.color, alpha*render.alpha, generated);
            break;
        case SceneShape::Sphere:
            r.DrawSphereTransformed(position,rotation,scale,render.radius,render.color,alpha*render.alpha,generated);
            break;
        case SceneShape::Mesh:
            DrawMeshOrPlaceholder(r, resources, render, position, rotation, scale, alpha, generated,skin,prepared,preparation,hint);
            break;
        case SceneShape::Compound:
        case SceneShape::ConvexHull:
        case SceneShape::TriangleMesh:
            break;  // handled by their owners
    }
}
}  // namespace

namespace {
SceneTransform PresentedBody(const RuntimeWorld& world, SceneObjectId id,
                             const DynamicBody& body, float alpha,
                             glm::vec3 scale=glm::vec3(1)) {
    SceneTransform pose{body.GetPresentedPosition(alpha), body.GetPresentedOrientation(alpha), scale};
    if(auto* network=world.NetworkIfLoaded())network->Presentation(id,pose);
    return pose;
}

// These values belong to one presentation sample. Camera texture handles,
// resource touches, culling and LOD still resolve in the individual pass.
// Mix object IDs before applying a threshold. Each lower density is a
// stable subset of the next one, including across saves and camera motion.
bool KeepOptionalVisual(SceneObjectId id, float density) {
    if(density==1.f)return true;
    id ^= id >> 30; id *= 0xbf58476d1ce4e5b9ULL;
    id ^= id >> 27; id *= 0x94d049bb133111ebULL;
    id ^= id >> 31;
    return float(id >> 40) < density * 16777216.f;
}

bool IsDecoration(const SceneRenderComponent& render) {
    return render.decorative && (render.shape==SceneShape::Mesh || render.shape==SceneShape::Box ||
                                 render.shape==SceneShape::Sphere || render.shape==SceneShape::Sprite);
}

bool InDecorativeRange(const SceneRenderComponent& render, const glm::vec3& position,
                       const std::optional<glm::vec3>& eye, float scale) {
    if(!eye||!render.decorativeDistance||!IsDecoration(render))return true;
    const auto delta=position-*eye;
    const float distance=render.decorativeDistance*scale;
    return glm::dot(delta,delta)<=distance*distance;
}

using JudasRender::PresentedObjects;
using JudasRender::SampleObject;

}

static void DrawWorldGeometry(Renderer& r, const RuntimeWorld& world, float alpha, const WorldDrawOptions& options,
                              PresentedObjects* objects, MeshPreparation* prepared = nullptr) {
    JUDAS_PROFILE_SCOPE("World culling and opaque submission");
    RendererProfileScope opaqueGPU(r, r.IsShadowPass() ? nullptr : "World opaque geometry");
    const auto before = r.Stats();
    auto& pass = r.StaticDrawStats();
    r.BeginMeshBatch();
    const auto& quality=r.Quality();
    std::optional<glm::vec3> eye;
    if(options.limitDecorativeDistance&&!r.IsShadowPass()) eye=glm::vec3(glm::inverse(r.ViewMatrix())[3]);
    const auto& statics = world.StaticRenderables();
    const auto* index = objects ? objects->visibility : nullptr;
    JudasRender::StaticVisibility::ForEach(index, statics.size(),
                                          &r.CurrentFrustum(), 1, pass, [&](std::size_t i) {
        const auto& s = statics[i];
        if(IsDecoration(s.render)&&!KeepOptionalVisual(s.id,quality.decorativeDensity))return;
        const auto* indexed = index ? index->Indexed(i) : nullptr;
        const auto [t, skin, layer, visible] = JudasRender::SampleStatic(world, i, alpha, objects, indexed);
        if(!visible)return;
        if(!InDecorativeRange(s.render,t.position,eye,quality.decorativeDistanceScale))return;
        r.SetRenderLayer(layer);
        ShadowMeshBindings* reuse = prepared && s.render.shape == SceneShape::Mesh && !s.render.textureCamera
                                  ? &prepared->objects[i] : nullptr;
        DrawRenderable(r, world.Resources(), s.render, t.position, t.rotation, t.scale, 1.0f,
                       world.CameraTexture(s.render.textureCamera), skin, s.id, reuse, prepared,
                       indexed ? indexed->mesh : MeshHandle{});
    });
    if (options.includeTerrain && world.HasPlanets()) {
        RendererProfileScope terrainGPU(r, r.IsShadowPass() ? nullptr : "Planet terrain");
        world.DrawPlanets(r);
    }
    world.DrawDeformables(r,alpha);
    if (world.HasRuntimeLandscapes()) {
        RendererProfileScope terrainGPU(r, r.IsShadowPass() ? nullptr : "Landscape terrain");
        world.DrawRuntimeTerrain(r);
    }
    world.DrawPhysicalBalances(r);
    r.SetMaterialBindings({});
    r.SetRenderLayer(0);
    const std::vector<DynamicBody>& bodies = world.DynamicBodies();
    const std::vector<RuntimeWorld::DynamicVisual>& visuals = world.DynamicVisuals();
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        const RuntimeWorld::DynamicVisual& v = visuals[i];
        if (!v.hasRender) continue;
        if(IsDecoration(v.render)&&!KeepOptionalVisual(v.id,quality.decorativeDensity))continue;
        const auto [pose, skin, layer, visible] = SampleObject(world, v.id, alpha, objects ? &objects->dynamics[i] : nullptr, false, [&] {
            return PresentedBody(world, v.id, bodies[i], alpha, v.scale);
        });
        if(!visible)continue;
        if(!InDecorativeRange(v.render,pose.position,eye,quality.decorativeDistanceScale))continue;
        r.SetRenderLayer(layer);
        const glm::vec3 position=pose.position;
        const glm::quat rotation=pose.rotation;
        if (v.render.shape == SceneShape::Compound) {
            r.SetMaterialBindings(BuildRenderMaterialBindings(world.Resources(),v.render));
            // Opaque children need depth writes too, including between the
            // sleeve and domes of a capsule. Translucent walls still cast.
            if (r.IsShadowPass() && !v.render.castShadows) continue;
            for (std::size_t part = 0; part < v.compoundBoxes.size(); ++part) {
                if (part != 0 && v.render.secondaryAlpha < 1.f && !r.IsShadowPass()) continue;
                const CompoundBox& box = v.compoundBoxes[part];
                DrawCompoundChild(r, world.Resources(), box, position, rotation,
                                  part == 0 ? v.render.color : v.render.secondaryColor,
                                  part == 0 ? v.render.alpha : 1.f);
            }
            continue;
        }
        auto* reuse = prepared && v.render.shape == SceneShape::Mesh && !v.render.textureCamera
                     ? &prepared->objects[statics.size() + i] : nullptr;
        DrawRenderable(r, world.Resources(), v.render, position, rotation, v.scale, 1.0f,
                       world.CameraTexture(v.render.textureCamera), skin, v.id, reuse, prepared);
    }

    r.SetMaterialBindings({});
    r.SetRenderLayer(0);
    // The fluid receives ordinary lighting/shadows in the colour pass; its
    // constantly rebuilt surface does not occupy the depth maps.

    r.EndMeshBatch();
    world.DrawHair(r);
    pass.visible += r.Stats().renderablesVisible - before.renderablesVisible;
    pass.draws += r.Stats().drawCalls - before.drawCalls;
    pass.triangles += r.Stats().triangles - before.triangles;
}

void DrawWorldGeometry(Renderer& renderer, const RuntimeWorld& world,                        float alpha, const WorldDrawOptions& options) {
    DrawWorldGeometry(renderer, world, alpha, options, nullptr);
}

void DrawWorldTransparents(Renderer& r, const RuntimeWorld& world, float alpha) {
    JUDAS_PROFILE_SCOPE("Particles and water presentation");
    RendererProfileScope transparentGPU(r, "World transparent geometry");
    r.FlushMaterialBlends();r.FlushSprites();r.SetMaterialBindings({});
    const std::vector<DynamicBody>& bodies = world.DynamicBodies();
    const std::vector<RuntimeWorld::DynamicVisual>& visuals = world.DynamicVisuals();
    if(world.BasicWaterEnabled()){
        const auto waters=world.BasicWaters(alpha);
        if(!waters.empty()){
            r.BeginTransparentPass();
            for(const auto& water:waters)if(world.RenderVisible(water.entity)){r.SetRenderLayer(world.RenderLayerOf(water.entity));r.DrawBasicWater(water,world.SimulationTimeSeconds());}
            r.SetRenderLayer(0);
            r.EndTransparentPass();
        }
    }

    if(const auto* grid=world.GridWater()){
        r.BeginTransparentPass();grid->Draw(r,alpha);r.EndTransparentPass();
    }

    bool anyCompound = false;
    for (const RuntimeWorld::DynamicVisual& v : visuals) {
        if (v.hasRender && world.RenderVisible(v.id) && v.render.shape == SceneShape::Compound &&
            v.render.secondaryAlpha < 1.f && v.compoundBoxes.size() > 1) {
            anyCompound = true;
            break;
        }
    }
    if (anyCompound) {
        r.BeginTransparentPass();
        for (std::size_t i = 0; i < bodies.size(); ++i) {
            const RuntimeWorld::DynamicVisual& v = visuals[i];
            if (!world.IsPublished(v.id) || !world.RenderVisible(v.id) || !v.hasRender ||
                v.render.shape != SceneShape::Compound || v.render.secondaryAlpha >= 1.f) continue;
            r.SetRenderLayer(world.RenderLayerOf(v.id));
            r.SetMaterialBindings(BuildRenderMaterialBindings(world.Resources(),v.render));
            const auto pose=PresentedBody(world,v.id,bodies[i],alpha,v.scale);
            const glm::vec3 position=pose.position;
            const glm::quat rotation=pose.rotation;
            for (std::size_t part = 1; part < v.compoundBoxes.size(); ++part) {
                const CompoundBox& box = v.compoundBoxes[part];
                DrawCompoundChild(r,world.Resources(),box,position,rotation,v.render.secondaryColor,v.render.secondaryAlpha);
            }
        }
        r.EndTransparentPass();
    }
    r.SetMaterialBindings({});

    if (world.GetAtmosphere()&&EntityRenderVisible(world,world.GetAtmosphere()->id)) {
        r.SetRenderLayer(world.RenderLayerOf(world.GetAtmosphere()->id));
        // Two faint shells mark the extent of the gas field; they are not
        // density, pressure or a collision boundary.
        const AtmosphereParameters& p = world.GetAtmosphere()->field.Parameters();
        const float base = p.referenceRadius;
        const float thickness = p.topRadius - base;
        const glm::vec3 centre = world.GetAtmosphere()->frame.originPosition;
        r.BeginTransparentPass();
        r.DrawSphere(centre, base + 0.90f * thickness, glm::vec3(0.35f, 0.58f, 0.82f), 0.035f);
        r.DrawSphere(centre, base + 0.40f * thickness, glm::vec3(0.35f, 0.62f, 0.88f), 0.045f);
        r.EndTransparentPass();
    }

    if (!world.Combustibles().empty() && world.GetAtmosphere()) {
        const RuntimeWorld::Atmosphere& atmosphere = *world.GetAtmosphere();
        r.BeginTransparentPass();
        for (const RuntimeWorld::Combustible& c : world.Combustibles()) {
            if(!EntityRenderVisible(world,c.id))continue;
            r.SetRenderLayer(world.RenderLayerOf(c.id));
            const ThermalBodyState* state = world.Combustion().State(c.handle);
            if (!state || state->burnRateKgPerSecond <= 0.0f) continue;
            const DynamicBody& body = bodies[c.dynamicIndex];
            const auto pose=PresentedBody(world,c.id,body,alpha);
            const glm::vec3 position=pose.position;
            const AtmosphereSample gas = atmosphere.field.Sample(position, atmosphere.frame);
            FirePresentationInput input;
            input.position = position;
            input.orientation = pose.rotation;
            input.burnRateKgPerSecond = state->burnRateKgPerSecond;
            input.temperatureKelvin = world.Combustion().PresentedTemperature(c.handle, alpha);
            input.bodyVelocity = world.Physics().GetLinearVelocity(c.handle);
            input.gasVelocity = gas.velocity;
            input.gasDensity = gas.density;
            input.gravityAcceleration = CelestialGravity::AccelerationFromPointMass(
                atmosphere.frame.originPosition, atmosphere.gravitationalParameter, position);
            input.sourceRadius = c.sourceRadius;
            for (const FireVisualPrimitive& primitive : BuildFirePresentation(input)) {
                r.DrawSphere(primitive.position, primitive.radius, primitive.color, primitive.alpha);
            }
        }
        r.EndTransparentPass();
    }

    // Runtime visual state is updated once in Simulation, never per camera.
    RendererProfileScope particleGPU(r, world.VisualEmitters().empty() ? nullptr : "Visual particles");
    for(auto& emitter:world.VisualEmitters()){
        if(!world.IsPublished(emitter.id)||!EntityRenderVisible(world,emitter.id))continue;
        r.SetRenderLayer(world.RenderLayerOf(emitter.id));
        if(!emitter.pool.settings.enabled)continue;
        const auto* definition=world.RuntimeDefinition(emitter.id);
        if(definition && definition->optionalParticlePresentation &&
           !KeepOptionalVisual(emitter.id,r.Quality().optionalParticleDensity))continue;
        if(const auto* entity=world.FindEntity(emitter.id))if(entity->lifecycle==EntityLifecycle::Destroyed)continue;
        const auto t=world.PresentedTransform(emitter.id,emitter.transform,alpha);
        const auto texture=world.Resources()?world.Resources()->TryGetTexture(emitter.pool.settings.textureAsset):TextureHandle{};
        if(emitter.gpu){
            // Resident state is view-independent. Each eye only prepares its
            // own GPU order/indirect command; no simulation or state download.
            VisualBounds bounds;
            r.DrawGpuParticles(*emitter.gpu,bounds,texture);
            continue;
        }
        const auto& particles=emitter.pool.Presentation(t.position,t.rotation,t.scale);
        r.DrawParticles(particles,emitter.pool.Bounds(),texture);
    }

    r.SetRenderLayer(0);

}





void RenderWorldFrame(Renderer& renderer, int width, int height, const RuntimeWorld& world,
                      const glm::mat4& view, const glm::mat4& projection,
                      const glm::vec3& shadowFocus, float alpha,float frameSeconds,WorldRenderPurpose purpose,const RenderTargetHandle* destination) {
    const bool observer=purpose==WorldRenderPurpose::Observer || purpose==WorldRenderPurpose::ObserverFrame;
    const bool advancePresentation=purpose!=WorldRenderPurpose::Observer;
    const bool mainView=purpose!=WorldRenderPurpose::Auxiliary;
    const bool graphicsWarmup=purpose==WorldRenderPurpose::GraphicsWarmup;
    const bool gameInterest=purpose==WorldRenderPurpose::Runtime || purpose==WorldRenderPurpose::Observer || graphicsWarmup;
    JUDAS_PROFILE_SCOPE("World render submission");
    renderer.ClearWeather();
    // Existing runtime statistics may accumulate across frames. Observe this
    // submission's delta without resetting the engine's diagnostic state.
    auto planetEye=world.view?world.view->pose.position:glm::vec3(glm::inverse(view)[3]);
    const double planetFov=world.view?glm::radians(double(world.view->fov)):2*std::atan(1./double(projection[1][1]));
    if(world.HasPlanets()||world.HasRuntimeLandscapes()){
    std::vector<PlanetView> planetViews;
    const auto origin=world.Settings().worldOrigin;
    if(observer){
        const auto eye=glm::vec3(glm::inverse(view)[3]);
        const bool orthographic=std::abs(projection[3][3])>.5f;
        planetViews.push_back({origin+glm::dvec3(eye),2*std::atan(1./double(projection[1][1])),unsigned(std::max(1,height)),orthographic?2./std::abs(double(projection[1][1])):0});
    }

    if(auto* players=world.PlayersIfLoaded();gameInterest&&players&&players->HasViews()){
        for(const auto& [_,p]:players->All())if(p.view){auto size=LocalPlayers::ViewSize(p.viewport,width,height);planetViews.push_back({origin+glm::dvec3(p.view->position),glm::radians(double(p.fov)),unsigned(std::max(1,size.y)),p.lens.projection==CameraProjectionKind::Orthographic?CameraVisibleHeight(p.lens):0});}
    }else if(gameInterest)planetViews.push_back({origin+glm::dvec3(planetEye),planetFov,unsigned(std::max(1,height)),world.view&&world.view->lens.projection==CameraProjectionKind::Orthographic?CameraVisibleHeight(world.view->lens):0});
    for(const auto& camera:world.PresentationCameras())if(camera.settings.enabled&&world.IsPublished(camera.id)){
        auto pose=world.PresentedTransform(camera.id,camera.transform,alpha);double fov=glm::radians(double(camera.settings.verticalFovDegrees));
        if(camera.hasFrustum)fov=2*std::atan(double(camera.frustum.w-camera.frustum.z)/(2*camera.settings.nearPlane));
        planetViews.push_back({origin+glm::dvec3(pose.position),std::clamp(fov,.011,3.12),unsigned(camera.settings.height),camera.settings.lens.projection==CameraProjectionKind::Orthographic?CameraVisibleHeight(camera.settings.lens):0});
    }
    world.PreparePlanets(renderer,planetViews,advancePresentation?frameSeconds:0);
    world.PrepareRuntimeTerrain(planetViews,advancePresentation?frameSeconds:0,renderer.Quality().heightfieldLodBias);
    }
    // Streaming interest, shadow charts and camera draws share one sample.
    // Moving a mesh between frames must sample it again.
    PresentedObjects presentedObjects;
    presentedObjects.statics.resize(world.StaticRenderables().size());
    presentedObjects.dynamics.resize(world.DynamicBodies().size());
    if(auto* assets=world.Resources();assets&&assets->VisualStreaming()){
        struct Interest {Frustum frustum;CategoryMask mask;};std::vector<Interest> interests;
        auto addView=[&](glm::vec3 position,glm::quat rotation,float fov,int vw,int vh,float nearPlane,float farPlane,CategoryMask mask,const CameraLens& lens){auto frame=BuildCameraFrame(position,rotation,fov,nearPlane,farPlane,lens,vw,vh);interests.push_back({Frustum(frame.projection*frame.view),mask});};
        if(auto* players=world.PlayersIfLoaded();gameInterest&&players&&players->HasViews()){for(const auto& [_,p]:players->All())if(p.view){auto size=LocalPlayers::ViewSize(p.viewport,width,height);addView(p.view->position,p.view->rotation,p.fov,size.x,size.y,p.nearPlane,p.farPlane,p.renderMask,p.lens);}}
        else if(gameInterest&&world.view){auto& v=*world.view;addView(v.pose.position,v.pose.rotation,v.fov,width,height,v.nearPlane,v.farPlane,world.Settings().mainCameraRenderMask,v.lens);}
        else if(gameInterest)interests.push_back({Frustum(projection*view),world.Settings().mainCameraRenderMask});
        if(observer)interests.push_back({Frustum(projection*view),world.Settings().mainCameraRenderMask});
        for(const auto& c:world.PresentationCameras())if(c.settings.enabled&&world.IsPublished(c.id)){auto pose=world.PresentedTransform(c.id,c.transform,alpha);auto v=glm::lookAt(pose.position,pose.position+pose.rotation*glm::vec3(0,0,-1),pose.rotation*glm::vec3(0,1,0));auto plane=c.hasClipPlane?ViewSpacePlane(v,c.clipNormal,c.clipPoint):glm::vec4(0);auto frame=BuildCameraFrame(pose.position,pose.rotation,c.settings.verticalFovDegrees,c.settings.nearPlane,c.settings.farPlane,c.settings.lens,c.settings.width,c.settings.height);if(c.hasFrustum||c.hasClipPlane)frame.projection=SecondaryCameraProjection(c.settings.verticalFovDegrees,float(frame.content.z)/frame.content.w,c.settings.nearPlane,c.settings.farPlane,c.hasFrustum?&c.frustum:nullptr,c.hasClipPlane?&plane:nullptr);interests.push_back({Frustum(frame.projection*frame.view),c.settings.renderMask});}
        // Use the same presentation owners as DrawWorldGeometry. Entities()
        // contains managed rigid bodies, not ordinary static renderables. Demand
        // all enabled views even on frames where a cached camera is not redrawn.
        auto requestInView = [&](const SceneRenderComponent& render, const SceneTransform& pose,
                                 unsigned layer) {
            auto matrix = glm::translate(glm::mat4(1), pose.position) *
                          glm::mat4_cast(pose.rotation) * glm::scale(glm::mat4(1), pose.scale);
            auto bounds = TransformBounds(assets->VisualMeshBounds(render.meshAsset), matrix);
            for (const auto& interest : interests)
                if ((interest.mask & CategoryBit(layer)) &&
                    interest.frustum.IsVisible(bounds)) {
                    assets->DemandVisual(render.meshAsset);
                    if (!render.shadowMeshAsset.empty()) assets->DemandVisual(render.shadowMeshAsset);
                    assets->DemandVisual(render.textureAsset);
                    break;
                }
        };
        auto demand = [&](SceneObjectId id, const SceneRenderComponent& render,
                          const SceneTransform& pose) {
            if (render.visible && render.shape == SceneShape::Mesh && world.RenderVisible(id))
                requestInView(render, pose, world.RenderLayerOf(id));
        };
        const auto& statics = world.StaticRenderables();
        for (std::size_t i = 0; i < statics.size(); ++i) {
            const auto& s = statics[i];
            if (!s.render.visible || s.render.shape != SceneShape::Mesh) continue;
            const auto* definition = world.RuntimeDefinition(s.id);
            if (!definition) continue;
            // Demand also covers terrain and deformables outside ordinary mesh draws.
            // Leave animated skin sampling at its normal point in the pass.
            if (definition->animation || definition->deformable || world.HasRuntimeTerrain(s.id)) {
                demand(s.id, s.render, world.PresentedTransform(s.id, {s.position, s.rotation, s.scale}, alpha));
                continue;
            }
            const auto owner = JudasRender::SampleStatic(world, i, alpha, &presentedObjects,
                                                          nullptr, definition);
            if (owner.visible) requestInView(s.render, owner.pose, owner.layer);
        }
        const auto& bodies = world.DynamicBodies();
        const auto& visuals = world.DynamicVisuals();
        for (size_t i = 0; i < bodies.size(); ++i)
            if (visuals[i].hasRender)
                demand(visuals[i].id, visuals[i].render,
                       PresentedBody(world,visuals[i].id,bodies[i],alpha,visuals[i].scale));
    }
    const auto beforeStats = renderer.Stats();
    // One sample owns one immutable lighting/environment decision. Auxiliary
    // cameras never run scripts or advance an animation/fade between passes.
    const SceneSettings settings = world.Settings();
    if(world.Resources())world.Resources()->RequestEnvironment(settings.environmentAsset);
    renderer.SetSceneAppearance(settings.linearRendering,settings.exposure,world.Resources()?world.Resources()->TryGetEnvironment(settings.environmentAsset):EnvironmentHandle{},settings.environmentIntensity,settings.environmentRotation,settings.environmentBackground,settings.backgroundColor);
    renderer.SetDiffuseProbe(settings.diffuseProbe);
    BindRoomProbes(renderer, world.Resources(), settings);
    renderer.SetRectAreaLight(settings.rectAreaLight ? &*settings.rectAreaLight : nullptr);
    renderer.SetLighting(settings.sunDirection, settings.sunEnabled?settings.sunColor*settings.sunIntensity:glm::vec3(0), settings.ambientColor);
    const std::vector<DynamicLight> lights = BuildWorldLights(world, alpha);
    const auto waterVolumes=world.BasicWaters(alpha);
    world.PrepareHair(renderer,alpha,planetEye);

    // Each camera receives its own relevance decision and actual shadow chart.
    // Targets/viewport are restored by Renderer; no pass borrows another eye's
    // directional coverage or stale spotlight assignment.
    presentedObjects.visibility = world.PresentationVisibility(renderer);
    presentedObjects.casterStats = &renderer.StaticCasterStats();
    // Directional history belongs to the renderer. Keep the ordinary snapshot
    // path when split, auxiliary or editor views may take turns.
    const auto* localPlayers = world.PlayersIfLoaded();
    const bool singleView = purpose == WorldRenderPurpose::Runtime && !destination &&
        world.PresentationCameras().empty() &&
        (!localPlayers || !localPlayers->HasViews());
    auto directionalSnapshot = JudasLighting::DirectionalSnapshot::Always;
    if (world.HasRuntimeLandscapes())
        directionalSnapshot = JudasLighting::DirectionalSnapshot::SkipOnChange;
    else if (singleView && world.StaticRenderables().size() >= JudasRender::StaticVisibility::kMinimumOwners)
        directionalSnapshot = JudasLighting::DirectionalSnapshot::SkipOnContinuedChange;
    std::optional<JudasLighting::ShadowScene> shadowScene;
    MeshPreparation prepared;
    auto preparedMeshes = [&]() { return prepared.objects.empty() ? nullptr : &prepared; };
    auto unshadowedLightPass = [&]() {
        renderer.SetDirectionalCascadeCount(0);
        renderer.SetDynamicLights(lights);
    };
    auto lightPass = [&]() {
        if (!renderer.ShadowsEnabled()) {
            unshadowedLightPass();
            return;
        }
        const bool reuse = settings.sunEnabled && world.Resources();
        // This sample's views borrow the same immutable inputs. Each view
        // still resolves camera textures, frustum membership and mesh LOD.
        JudasLighting::PrepareRuntimeShadows(renderer,settings,lights,directionalSnapshot,
            [&](const std::vector<Frustum>& charts) -> const JudasLighting::ShadowScene& {
                // An indexed snapshot covers only this view's charts. The
                // unfiltered snapshot remains shareable across all cameras.
                if (!shadowScene || presentedObjects.visibility)
                    shadowScene.emplace(JudasLighting::RuntimeShadowScene(world,alpha,&presentedObjects,charts));
                return *shadowScene;
            },[&]{
            if (reuse && prepared.objects.empty())
                prepared.objects.resize(world.StaticRenderables().size() + world.DynamicBodies().size());
            DrawWorldGeometry(renderer,world,alpha,WorldDrawOptions{},&presentedObjects,reuse ? &prepared : nullptr);
        });
    };
    (void)shadowFocus;
    // Secondary views are presentation passes only.
    if (advancePresentation && !world.PresentationCameras().empty()) {
        world.BindCameraRenderer(renderer);
        const auto frame = graphicsWarmup ? 0 : world.NextCameraFrame();
        for (auto& camera : world.PresentationCameras()) {
            if(!world.IsPublished(camera.id))continue;
            if (!camera.settings.enabled || frame % camera.settings.updateEveryFrames != 0 ||
                (graphicsWarmup && camera.target.IsValid())) continue;
            glm::vec3 position = camera.transform.position;
            glm::quat rotation = glm::normalize(camera.transform.rotation);
            if (const auto* entity = world.FindEntity(camera.id)) {
                if (entity->lifecycle == EntityLifecycle::Destroyed) {
                    renderer.DestroyRenderTarget(camera.target); camera.target = {}; continue;
                }
                if (entity->lifecycle != EntityLifecycle::Active) continue;
                const auto t=world.PresentedTransform(camera.id,camera.transform,alpha);
                position=t.position;rotation=t.rotation;
            }
            if (camera.staticBody.IsValid()) {
                const auto pose = world.Physics().GetTransform(camera.staticBody);
                position = pose.position; rotation = pose.rotation;
            }
            const auto presented=world.PresentedTransform(camera.id,SceneTransform{position,rotation,camera.transform.scale},alpha);
            position=presented.position;rotation=presented.rotation;
            const auto& c = camera.settings;
            if (c.width != camera.attemptedWidth || c.height != camera.attemptedHeight || camera.attemptedLinear!=settings.linearRendering) camera.allocationAttempted = false;
            if (!camera.allocationAttempted) {
                camera.allocationAttempted = true;
                camera.attemptedLinear=settings.linearRendering;camera.attemptedWidth = c.width; camera.attemptedHeight = c.height;
                renderer.ResizeRenderTarget(camera.target, c.width, c.height, camera.error);
                if (!camera.error.empty()) std::fprintf(stderr, "camera %llu: %s\n", static_cast<unsigned long long>(camera.id), camera.error.c_str());
            }
            if (!renderer.BeginRenderTarget(camera.target)) continue;
            camera.targetSize=renderer.RenderTargetSize(camera.target);
            JUDAS_PROFILE_SCOPE("Secondary camera");
            RendererProfileScope cameraGPU(renderer,"Secondary camera",camera.id);
            const glm::mat4 cameraView=glm::lookAt(position, position + rotation * glm::vec3(0,0,-1), rotation * glm::vec3(0,1,0));
            const glm::vec4 viewPlane=camera.hasClipPlane?ViewSpacePlane(cameraView,camera.clipNormal,camera.clipPoint):glm::vec4(0);
            auto frame=BuildCameraFrame(position,rotation,c.verticalFovDegrees,c.nearPlane,c.farPlane,c.lens,camera.targetSize.x,camera.targetSize.y);
            if(camera.hasFrustum||camera.hasClipPlane)frame.projection=SecondaryCameraProjection(c.verticalFovDegrees,float(frame.content.z)/frame.content.w,c.nearPlane,c.farPlane,camera.hasFrustum?&camera.frustum:nullptr,camera.hasClipPlane?&viewPlane:nullptr);
            renderer.SetCameraFrame(frame);
            world.PrepareWeather(renderer,world.Settings().worldOrigin+glm::dvec3(position),camera.id);
            renderer.SetRenderMask(c.renderMask);
            if (c.shadows) {
                lightPass();
            } else {
                unshadowedLightPass();
            }
            renderer.SetBasicWaterVolumes(waterVolumes);
            DrawWorldGeometry(renderer, world, alpha, WorldDrawOptions{}, &presentedObjects, preparedMeshes());
            DrawWorldTransparents(renderer, world, alpha);
            renderer.DrawWeather(true);
            renderer.EndRenderTarget(); if (!graphicsWarmup) ++camera.updates;
        }
    }
    if(mainView) {
    if(auto* players=world.PlayersIfLoaded();!observer&&players&&players->HasViews()){
        if(!destination)renderer.BeginMainView({width,height},false);
        players->BindRenderer(renderer);
        // Each view borrows the same immutable presented world and shadow maps.
        // No extra simulation, input dispatch or audio update occurs per camera.
        for(auto& entry:players->All()){auto& p=entry.second;if(!p.view)continue;
            const auto size=LocalPlayers::ViewSize(p.viewport,width,height);const int vw=size.x,vh=size.y;
            if(p.attemptedSize!=size||p.attemptedLinear!=settings.linearRendering||(!p.target.IsValid()&&p.renderError.empty())){p.attemptedSize=size;p.attemptedLinear=settings.linearRendering;renderer.ResizeRenderTarget(p.target,vw,vh,p.renderError,true);}
            if(!p.renderError.empty()||!renderer.BeginRenderTarget(p.target))continue;
            JUDAS_PROFILE_SCOPE("Local player view");RendererProfileScope playerGPU(renderer,"Local player view",p.id);
            const auto& pose=*p.view;const auto q=pose.rotation;
            renderer.SetCameraFrame(BuildCameraFrame(pose.position,q,p.fov,p.nearPlane,p.farPlane,p.lens,vw,vh));
            world.PrepareWeather(renderer,world.Settings().worldOrigin+glm::dvec3(pose.position),p.id|(uint64_t(1)<<63));
            renderer.SetRenderMask(p.renderMask);lightPass();
            renderer.SetBasicWaterVolumes(waterVolumes);
            DrawWorldGeometry(renderer,world,alpha,WorldDrawOptions{true,gameInterest&&!observer}, &presentedObjects, preparedMeshes());DrawWorldTransparents(renderer,world,alpha);renderer.DrawWeather(true);renderer.EndRenderTarget();
        }
        if(destination&&!renderer.BeginRenderTarget(*destination))return;
        renderer.ClearWeather();renderer.BeginFrame(width,height);renderer.EndFrame();renderer.BeginUIFrame(width,height);
        for(auto& entry:players->All()){auto& p=entry.second;if(p.view&&p.renderError.empty())renderer.DrawUIImage({p.viewport.x*width,p.viewport.y*height},{p.viewport.z*width,p.viewport.w*height},renderer.RenderTargetTexture(p.target),{1,1,1,1},false,true);}
        renderer.EndUIFrame();
    }else{
    if(destination&&!renderer.BeginRenderTarget(*destination))return;
    const bool scaledAllowed=(purpose==WorldRenderPurpose::Runtime||graphicsWarmup)&&
        (!world.view||!world.view->lens.pixelPerfect);
    const glm::ivec2 output{width,height};
    const auto size=destination?output:renderer.BeginMainView(output,scaledAllowed);
    renderer.BeginFrame(size.x,size.y);
    JUDAS_PROFILE_SCOPE("Main camera");
    RendererProfileScope mainGPU(renderer,"Main camera");
    if(!observer&&world.view){const auto& v=*world.view;auto q=v.pose.rotation;
        auto frame=BuildCameraFrame(v.pose.position,q,v.fov,v.nearPlane,v.farPlane,v.lens,width,height);
        if(size!=output){
            // A perspective or ordinary orthographic view retains its native
            // camera projection for mouse rays. Only raster dimensions change.
            frame.viewport=size;
            frame.content={0,0,size.x,size.y};
        }
        renderer.SetCameraFrame(frame);
    }else renderer.SetCamera(view, projection);
    world.PrepareWeather(renderer,world.Settings().worldOrigin+glm::dvec3(glm::inverse(renderer.ViewMatrix())[3]),observer?UINT64_MAX-1:0);
    renderer.SetRenderMask(settings.mainCameraRenderMask);
    lightPass();
    renderer.SetBasicWaterVolumes(waterVolumes);
    DrawWorldGeometry(renderer, world, alpha, WorldDrawOptions{true,gameInterest&&!observer}, &presentedObjects, preparedMeshes());
    DrawWorldTransparents(renderer, world, alpha);
    renderer.DrawWeather();
    renderer.EndFrame();
    if(!destination)renderer.EndMainView(output);
    }
    if(destination)renderer.EndRenderTarget(/*restoreCamera=*/false);
    }
    const auto& stats=renderer.Stats();
    JUDAS_PROFILE_COUNTER("Instanced draw submissions",stats.instancedDraws-beforeStats.instancedDraws,ProfileCounterMode::Sum);
    // Renderer statistics accumulate in the runtime, while the editor may
    // reset them. Publish deltas for this complete world submission in either
    // case, after transparent/material work has finished. Do not reset shared
    // statistics or label lifetime transfer totals as per-frame work.
    JUDAS_PROFILE_COUNTER("Presentation upload bytes (view/light/instances/billboards)",double(stats.uploadedBytes-beforeStats.uploadedBytes),ProfileCounterMode::Sum);
    JUDAS_PROFILE_COUNTER("Presentation upload calls",double(stats.uploadCalls-beforeStats.uploadCalls),ProfileCounterMode::Sum);
    JUDAS_PROFILE_COUNTER("Material applications",double(stats.materialApplications-beforeStats.materialApplications),ProfileCounterMode::Sum);
    JUDAS_PROFILE_COUNTER("Material uniform publishes",double(stats.materialUniformPublishes-beforeStats.materialUniformPublishes),ProfileCounterMode::Sum);
    JUDAS_PROFILE_COUNTER("Material uniform reuses",double(stats.materialUniformReuses-beforeStats.materialUniformReuses),ProfileCounterMode::Sum);
    JUDAS_PROFILE_COUNTER("Instances submitted",stats.instances-beforeStats.instances,ProfileCounterMode::Sum);
    JUDAS_PROFILE_COUNTER("Light tile overflow",stats.lightTileOverflow-beforeStats.lightTileOverflow,ProfileCounterMode::Sum);
    JUDAS_PROFILE_COUNTER("Light grid GPU bytes",stats.lightBytes,ProfileCounterMode::Latest);
    JUDAS_PROFILE_COUNTER("Shadow GPU bytes",stats.shadowBytes,ProfileCounterMode::Latest);
    JUDAS_PROFILE_COUNTER("Submitted draws all passes",stats.drawCalls-beforeStats.drawCalls,ProfileCounterMode::Sum);
    JUDAS_PROFILE_COUNTER("Submitted triangles all passes",stats.triangles-beforeStats.triangles,ProfileCounterMode::Sum);
    JUDAS_PROFILE_COUNTER("Visible renderables all passes",stats.renderablesVisible-beforeStats.renderablesVisible,ProfileCounterMode::Sum);
    JUDAS_PROFILE_COUNTER("Frustum rejected all passes",stats.renderablesCulled-beforeStats.renderablesCulled,ProfileCounterMode::Sum);
    JUDAS_PROFILE_COUNTER("Camera static owners visited",stats.staticCamera.visited-beforeStats.staticCamera.visited,ProfileCounterMode::Sum);
    JUDAS_PROFILE_COUNTER("Shadow static owners visited",stats.staticShadow.visited-beforeStats.staticShadow.visited,ProfileCounterMode::Sum);
    JUDAS_PROFILE_COUNTER("Static caster snapshot visits",stats.staticCasters.visited-beforeStats.staticCasters.visited,ProfileCounterMode::Sum);
    JUDAS_PROFILE_COUNTER("Layer rejected all passes",stats.layerRejectedDraws-beforeStats.layerRejectedDraws,ProfileCounterMode::Sum);
    JUDAS_PROFILE_COUNTER("Particles submitted",stats.particlesSubmitted-beforeStats.particlesSubmitted,ProfileCounterMode::Sum);
    JUDAS_PROFILE_COUNTER("Secondary passes",stats.offscreenPasses-beforeStats.offscreenPasses,ProfileCounterMode::Sum);
    JUDAS_PROFILE_COUNTER("Reused shadow charts",stats.reusedShadowPasses-beforeStats.reusedShadowPasses,ProfileCounterMode::Sum);
}

namespace {
void SetAuthoredSceneAppearance(Renderer& r, const Scene& scene, ResourceManager& assets) {
    const auto& settings = scene.Settings();
    assets.RequestEnvironment(settings.environmentAsset);
    r.SetRectAreaLight(settings.rectAreaLight ? &*settings.rectAreaLight : nullptr);
    r.SetLighting(settings.sunDirection,
        settings.sunEnabled ? settings.sunColor * settings.sunIntensity : glm::vec3(0),
        settings.ambientColor);
    r.SetSceneAppearance(settings.linearRendering, settings.exposure,
        assets.TryGetEnvironment(settings.environmentAsset), settings.environmentIntensity,
        settings.environmentRotation, settings.environmentBackground, settings.backgroundColor);
    r.SetDiffuseProbe(settings.diffuseProbe);
    BindRoomProbes(r, &assets, settings);
    r.SetRenderMask(settings.mainCameraRenderMask);
}
}

void DrawAuthoredWaterSurfaces(Renderer& r, const Scene& scene, ResourceManager& assets,bool basicWater) {
    if (r.IsShadowPass()) return;
    const bool hasWater = std::any_of(scene.Objects().begin(), scene.Objects().end(),
        [basicWater](const SceneObject& o) { return o.renderVisible &&
            ((basicWater&&o.basicWater&&o.basicWater->enabled)||
             (o.fluidVolume&&o.fluidVolume->fillHeight>0)); });
    if (!hasWater) return;
    // All opaque geometry, including neighbouring regions, must be submitted
    // before this pass. Transparent water deliberately does not write depth.
    r.EndMeshBatch();
    r.FlushMaterialBlends();
    SetAuthoredSceneAppearance(r, scene, assets);
    r.SetMaterialBindings({});
    r.BeginTransparentPass();
    for (const auto& o : scene.Objects()) {
        if (!o.renderVisible) continue;
        r.SetRenderLayer(o.renderLayer);
        if(basicWater&&o.basicWater) {
            BasicWaterInstance water{*o.basicWater,o.transform.position,glm::normalize(o.transform.rotation),o.id};
            const SceneObject *root=nullptr;
            if(auto *p=PlanetGeography::Find(scene,o.id,root);p && p->ocean) {
                water.oceanCenter=root->planet->center-scene.Settings().worldOrigin;
                water.oceanRadius=root->planet->radius+p->frame.altitude;
            }
            r.DrawBasicWater(water,0);
        }
        if(o.fluidVolume&&o.fluidVolume->fillHeight>0){
            const auto& f=*o.fluidVolume;BasicWaterSettings style;style.color=f.color;style.opacity=f.opacity;
            style.halfExtents={f.HalfExtents().x*o.transform.scale.x,f.fillHeight*o.transform.scale.y,f.HalfExtents().z*o.transform.scale.z};
            style.waveAmplitude=0;
            const auto top=o.transform.position+o.transform.rotation*glm::vec3(0,f.fillHeight*o.transform.scale.y,0);
            if(f.fillOutline.empty())r.DrawBasicWater(style,top,o.transform.rotation,0);
            else{
                for(auto& patch:JudasWater::PreviewPatches(f.fillOutline)){
                    for(auto& p:patch)
                        p=(p-glm::vec2(f.HalfExtents().x,f.HalfExtents().z))*glm::vec2(o.transform.scale.x,o.transform.scale.z);
                    style.footprint=std::move(patch);
                    r.DrawBasicWater(style,top,o.transform.rotation,0);
                }
            }
        }
    }
    r.SetRenderLayer(0);
    r.EndTransparentPass();
}

void DrawAuthoredScene(Renderer& r,const Scene& scene,ResourceManager& assets){
    DrawAuthoredScene(r,scene,assets,true);
}
void DrawAuthoredScene(Renderer& r, const Scene& scene, ResourceManager& assets, bool basicWater,
                       std::string_view previewMesh) {
    JUDAS_PROFILE_SCOPE("Editor authored submission");
    r.BeginMeshBatch();
    SetAuthoredSceneAppearance(r, scene, assets);
    for (const SceneObject& o : scene.Objects()) {
        if(!o.renderVisible)continue;
        r.SetRenderLayer(o.renderLayer);
        const glm::vec3 position = o.transform.position;
        const glm::quat rotation = glm::normalize(o.transform.rotation);
        if (o.render&&o.render->visible) {
            const SceneRenderComponent& render = *o.render;
            if(render.shape!=SceneShape::Mesh)r.SetMaterialBindings(BuildRenderMaterialBindings(&assets,render));
            if (render.shape == SceneShape::Mesh) {
                if (!previewMesh.empty() && render.meshAsset == previewMesh) continue;
                // Edit mode expresses demand by requesting each frame (a
                // hit once loaded); the editor holds the references.
                assets.RequestMesh(render.meshAsset);
                if (!render.shadowMeshAsset.empty()) assets.RequestMesh(render.shadowMeshAsset);
                if (!render.textureAsset.empty()) assets.RequestTexture(render.textureAsset);
                DrawMeshOrPlaceholder(r, &assets, render, position, rotation, o.transform.scale, 1.0f);
            } else if (render.shape == SceneShape::Compound && o.body) {
                for (std::size_t part = 0; part < o.body->compoundBoxes.size(); ++part) {
                    const CompoundBox& box = o.body->compoundBoxes[part];
                    DrawCompoundChild(r,&assets,box,position,rotation,part==0?render.color:render.secondaryColor,render.alpha);
                }
            } else {
                DrawRenderable(r, &assets, render, position, rotation, o.transform.scale, 1.0f,{},nullptr,o.id);
            }
        }
        // Authored liquid is shown as its particle lattice bounds.

    }
    r.SetRenderLayer(0);
    r.SetMaterialBindings({});
    r.EndMeshBatch();
    r.FlushSprites();
    if(basicWater)DrawAuthoredWaterSurfaces(r, scene, assets);
}



// Authored edit preview is deliberately clock-zero. Playing creates independent
// deterministic field state; drawing the inspector never advances simulation.
WeatherSample SampleAuthoredWeather(const Scene& scene,glm::dvec3 eye){
    std::vector<const SceneObject*> owners;for(const auto& o:scene.Objects())if(o.weather&&o.weather->enabled)owners.push_back(&o);
    std::sort(owners.begin(),owners.end(),[](const auto* a,const auto* b){return a->weather->priority==b->weather->priority?a->id<b->id:a->weather->priority<b->weather->priority;});
    WeatherSample result;result.profile.cloudCoverage=0;result.profile.cloudDensity=0;result.profile.wind=glm::dvec3(0);result.profile.gust=0;
    for(const auto* o:owners){std::string error;auto settings=RuntimeWorld::ResolveWeatherSettings(*o,scene.Settings().worldOrigin);if(!ValidateWeatherSettings(settings,error))continue;auto next=WeatherRuntime(settings).Sample(eye);if(!next.active)continue;const double w=next.weight;auto previous=result;result=next;result.profile=BlendWeatherProfiles(previous.profile,next.profile,w);result.cloudOffset=glm::mix(previous.cloudOffset,next.cloudOffset,w);result.wind=glm::mix(previous.wind,next.wind/w,w);result.airDensity=glm::mix(previous.airDensity,next.airDensity/w,w);result.weight=previous.weight+(1-previous.weight)*w;}
    return result;
}
