#include <array>
#pragma once
#include "DiffuseProbe.h"
#include <optional>
#include "Classification.h"

#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "TextLayout.h"
#include "Light.h"
#include "lighting/RectAreaLight.h"
#include "RenderLightGrid.h"
#include "MeshData.h"
#include "DebugDraw.h"
#include "TextureData.h"
#include "Material.h"
#include "terrain/TerrainMaterial.h"
#include "Sprite.h"
#include "CameraLens.h"
#include "Environment.h"
#include <map>
#include "ResourceTrace.h"
#include "Visibility.h"
#include "VisualParticles.h"
#include "GraphicsApi.h"
#include "render/GraphicsCapabilities.h"
#include "render/GraphicsQuality.h"
#include "render/MaterialUniformBatch.h"

namespace JudasRender {class ShadowPassCache;struct RendererInfrastructure;struct MeshInstance;}
namespace JudasParticles {class GpuParticles;}
namespace JudasWater {struct SurfaceField; class WorldSystem;}
namespace TerrainV2 {class RenderPages;}

struct WeatherSample;
struct WeatherShelterGrid;

#include "render/RenderTypes.h"

// Milestone 30: what Renderer actually submitted since the last
// ResetStats — counted at the draw call, not estimated. `drawCalls` and
// `triangles` include shadow-pass submissions (each shadow pass re-draws
// the scene); `shadowPasses` says how many such passes ran; `debugLines`
// counts line segments, which are not triangles.
#define JUDAS_RENDER_STATS_VERSION 6
struct RenderStats {
    StaticTraversalStats staticCamera, staticShadow, staticCasters;
    unsigned int drawCalls = 0;
    unsigned int layerRejectedDraws=0,layerRejectedEmitters=0;
    unsigned int renderablesConsidered=0,renderablesVisible=0,renderablesCulled=0;
    unsigned int particleEmittersConsidered=0,particleEmittersVisible=0,particleEmittersCulled=0,particlesSubmitted=0;
    unsigned int triangles = 0;
    unsigned int shadowPasses = 0;
    unsigned int instancedDraws=0,instances=0,lightTileOverflow=0,lightRejected=0,maxTileLights=0;
    std::size_t lightBytes=0,instanceBytes=0,shadowBytes=0;
    unsigned int lodReducedInstances=0;
    // Count visible LOD choices once before batching. A second depth draw
    // must not look like a change in the selected level of detail.
    struct DetailSelection {
        unsigned meshes=0, reduced=0, grids=0;
        std::uint32_t meshHash=0, gridHash=0;
    } cameraDetail, shadowDetail;
    unsigned depthDraws=0, depthTriangles=0, singleDepthDraws=0, solidDraws=0;
    // drawCalls includes one call per grouped run. Its indexed commands
    // still draw all the original instances and triangles.
    unsigned distantGroups=0, distantCommands=0, distantTriangles=0;
    unsigned int dynamicLights = 0;  // active view, after relevance selection
    unsigned int offscreenPasses = 0;
    unsigned int feedbackFallbacks = 0;
    unsigned int targetDeletionFailures = 0;
    unsigned int debugLines = 0;
    // Actual bytes/calls for view, light, mesh-instance and billboard uploads.
    // This excludes asset residency, UI, skin palettes and transient water meshes.
    std::uint64_t uploadedBytes=0, uploadCalls=0, materialApplications=0;
    std::uint64_t materialUniformPublishes=0, materialUniformReuses=0;
    unsigned reusedShadowPasses=0;
    // Indirect draws are exact; live samples are delayed GPU observations, not
    // a fabricated current-frame triangle/submission count.
    unsigned gpuParticleDraws=0;
    std::uint64_t gpuParticleLiveSample=0,gpuParticleSampleTick=0;
};

// Owns the GL objects and draw calls. Low-level calls (glClear, glDrawArrays,
// ...) come from an external API, but the *concept* of "begin a frame / set
// the active camera / draw a mesh / end a frame" is this engine's own
// boundary, and is what has to survive a future move to a different graphics
// API. Callers (Application, gameplay code, model/texture loaders) never
// touch OpenGL directly — see docs/ARCHITECTURE.md, "Milestone 9," for why
// this boundary held even once textures/lighting/indexed meshes arrived.
struct BasicWaterInstance;

class Renderer {
public:
    Renderer();
    ~Renderer();
    bool Init();
    const GraphicsCapabilities& Capabilities() const { return m_capabilities; }
    MaterialHandle CreateMaterial(const MaterialDefinition&);
    void DestroyMaterial(MaterialHandle);
    EnvironmentHandle CreateEnvironment(const EnvironmentData&);
    void DestroyEnvironment(EnvironmentHandle);
    // The terrain pass reuses the ordinary lighting/HDR/shadow shaders. A
    // bounded four-layer blend owns no collision or world state.
    void BeginTerrainMaterial(TextureHandle weights,const std::array<TextureHandle,4>& layers,
                              const std::array<glm::vec3,4>& colours,const glm::mat4& worldToTerrain);
    void BeginTerrainMaterial(TextureHandle weights,const std::array<TextureHandle,4>& layers,
                              const std::array<glm::vec3,4>& colours,const glm::mat4& worldToTerrain,
                              const TerrainV2::MaterialDetail& detail,TextureHandle normal);
    void SetTerrainWeightPage(TextureHandle weights, glm::vec4 sourceRect);
    void EndTerrainMaterial();
    // One reusable grid per resolution, with lossless source height samples.
    // Bounds and source sample coordinates are independent of the render LOD.
    void DrawTerrainGrid(TextureHandle heights,unsigned cells,glm::vec4 sampleRect,
                         glm::vec4 edgeStrides,glm::vec2 dimensions,float spacing,
                         const glm::vec3& position,const glm::quat& rotation,float width,
                         float minimum,float maximum,const glm::vec3& colour,float alpha,
                         glm::vec2 coverage={0,1}, bool preparedPage=false, unsigned cellsZ=0, float depth=0);
    // Called at the existing scene loading barrier for resident mesh/material pairs.
    void PrepareMeshRelief(MeshHandle,const std::vector<MaterialBinding>&);
    void SetMaterialBindings(const std::vector<MaterialBinding>& slots){m_materialBindings=slots;}
    void SetDiffuseProbe(const std::optional<DiffuseProbe>& probe){
        if(probe && probe->Valid()) m_diffuseProbe=probe;
        else m_diffuseProbe.reset();
    }
    void SetRoomProbe(EnvironmentHandle map, glm::vec3 centre, glm::vec3 halfSize,
                      float blend, float intensity, unsigned slot=0) {
        if(slot < m_rooms.size()) m_rooms[slot] = {map, centre, halfSize, blend, intensity};
    }
    void SetSceneAppearance(bool linear,float exposure,EnvironmentHandle environment,float intensity,const glm::quat& rotation,bool background,const glm::vec3& colour={.08f,.09f,.11f});
    void FlushMaterialBlends();
    unsigned TextureUnitLimit()const{return m_textureUnitLimit;}
    std::size_t AppearanceBytes()const;

    unsigned BeginProfilePass(const char* name,std::uint64_t camera=0);
    void EndProfilePass(unsigned token);
    void PollProfileGPU();
    // Generated resources belong to runtime presentation, not disk assets.
    RenderTargetHandle CreateRenderTarget(int width, int height, std::string& error,bool display=false);
    bool ResizeRenderTarget(RenderTargetHandle& target, int width, int height, std::string& error,bool display=false);
    void DestroyRenderTarget(RenderTargetHandle target);
    TextureHandle RenderTargetTexture(RenderTargetHandle target) const;
    std::uintptr_t EditorImageToken(TextureHandle) const;
    // CPU metadata only; invalid/stale handles have no dimensions.
    glm::ivec2 TextureSize(TextureHandle) const;
    glm::ivec2 RenderTargetSize(RenderTargetHandle target) const;
    void FinishForDiagnostics() const;
    // Preserve is for compositing an already resolved image (for example its HUD).
    bool BeginRenderTarget(RenderTargetHandle target, bool preserveContents = false);
    // World presentation may retain its final camera for a subsequent overlay.
    void EndRenderTarget(bool restoreCamera = true);
    struct TargetDiagnostics { glm::ivec4 viewport{0}; bool defaultFramebuffer = false;
        std::size_t liveTargets = 0; bool passActive = false; };
    TargetDiagnostics RenderTargetDiagnostics() const;
    void Shutdown();
    // Optional observation of actual GPU operations; installed before Init.
    void SetResourceTrace(ResourceTrace trace) { m_resourceTrace = std::move(trace); }

    // Clears the color and depth buffers and sets the viewport to the given
    // window size.
    void BeginFrame(int windowWidth, int windowHeight);

    // Sets the view/projection matrices used by all Draw* calls until the
    // next SetCamera call. Recomputing this every frame (rather than
    // reacting to a resize event) is what keeps the projection's aspect
    // ratio correct across window resizes.
    void SetCamera(const glm::mat4& view, const glm::mat4& projection);
    void SetCameraFrame(const CameraFrame&);
    void QueueSprite(const SpriteSettings&,glm::vec3 position,glm::quat rotation,glm::vec3 scale,
                     TextureHandle,glm::vec4 tint,std::uint64_t identity);
    void FlushSprites();
    // M86 presentation only. Absolute binary64 input is reduced to a camera
    // chart before GPU upload. Quality never participates in weather forces.
    // 0 disables visuals, 1 uses quarter-resolution clouds, 2 half resolution.
    void SetWeather(const WeatherSample&, glm::dvec3 absoluteEye, unsigned quality=1);
    void ClearWeather();
    void SetWeatherShelter(const WeatherShelterGrid&);
    void DrawWeather(bool secondary=false);
    struct WeatherDiagnostics {
        std::size_t bytes=0; unsigned cloudWidth=0,cloudHeight=0,marchSteps=0,particles=0,allocations=0,cachedTargets=0;
        bool enabled=false,ready=false; std::string error;
    };
    WeatherDiagnostics WeatherStats()const;
    const glm::mat4& ViewMatrix()const{return m_view;}
    const glm::mat4& ProjectionMatrix()const{return m_projection;}
    void SetBasicWaterVolumes(const std::vector<BasicWaterInstance>& waters);
    void SetCullingEnabled(bool enabled){m_cullingEnabled=enabled;}
    bool CullingEnabled()const{return m_cullingEnabled;}
    const Frustum& CurrentFrustum() const { return m_frustum; }
    void SetRenderMask(CategoryMask mask){m_renderMask=mask;}
    void SetRenderLayer(unsigned layer){m_renderLayer=layer;}
    bool AllowsLayer(unsigned layer)const{return (m_renderMask&CategoryBit(layer))!=0;}
    bool AcceptsCurrentLayer()const{return m_shadowPassActive||AllowsLayer(m_renderLayer);}
    bool IsVisible(const VisualBounds& bounds)const{return !m_cullingEnabled || m_frustum.IsVisible(bounds);}
    void DrawSphereTransformed(const glm::vec3& p,const glm::quat& q,const glm::vec3& scale,float radius,const glm::vec3& color,float alpha,TextureHandle texture){DrawMesh(m_sphereMesh,p,q,scale*radius,texture,color,alpha);}
    void DrawParticles(const std::vector<ParticleBillboard>& particles,const VisualBounds& bounds,TextureHandle texture={});
    void DrawGpuParticles(JudasParticles::GpuParticles&,const VisualBounds&,TextureHandle texture={});

    // Milestone 9: the demo's one directional light, plus a small constant
    // ambient term. `direction` points FROM a lit surface TOWARD the light
    // (i.e. already negated from "the direction the light travels") — see
    // docs/ARCHITECTURE.md, "Milestone 9, Lighting," for the exact
    // convention and why it is a plain world-space vector with no relation
    // to gravity, local up, or any other Judas concept. Called once per
    // frame alongside SetCamera; this demo's light never changes, but nothing
    // stops a future caller from varying it frame to frame the same way the
    // camera already does.
    void SetLighting(const glm::vec3& direction, const glm::vec3& lightColor,
                      const glm::vec3& ambientColor);

    // One persistent, unshadowed PBR emitter per renderer. Publish before drawing
    // each view. Null clears it. Invalid data clears it and returns false.
    bool SetRectAreaLight(const RectAreaLight* light);

    // Rebuild the active camera's bounded screen tile lists. Call after its
    // SetCamera and target/viewport selection. See RenderLightGrid limits and
    // RenderStats overflow diagnostics; ordering never chooses the first five.
    void SetDynamicLights(const std::vector<DynamicLight>& lights);
    // Explicit pass scope. Transparent/skinned/masked draws retain their ordered
    // path. Compatible opaque draws share one upload and one instanced draw.
    void SetPrimitiveIdentity(std::uint64_t id);
    void DrawAxialPart(glm::vec3 position,glm::quat rotation,float radius,float halfHeight,
                       bool capsule,glm::vec3 color,float alpha);
    void SetMeshLodMultiplier(float value){m_meshLodMultiplier=value;}
    void SetBlockCompressionEnabled(bool enabled){m_allowBlockCompression=enabled;}
    size_t TextureResidentBytes(TextureHandle)const;
    size_t MeshResidentBytes(MeshHandle)const;
    size_t MaterialResidentBytes(MaterialHandle)const;
    size_t EnvironmentResidentBytes(EnvironmentHandle)const;
    size_t ResourceSlotCount()const{return m_meshes.size()+m_textures.size()+m_materials.size();}
    void BeginMeshBatch();
    void EndMeshBatch();
    void SetBatchingEnabled(bool value){m_batchingEnabled=value;}
    void SetShadowBudget(unsigned n){m_graphicsQuality.localShadowBudget=std::min(n,8u);}
    unsigned ShadowBudget()const{return m_graphicsQuality.localShadowBudget;}
    const GraphicsQuality& Quality() const { return m_graphicsQuality; }
    bool SupportsGraphicsQuality() const { return !m_nativeMesh; }
    bool SupportsIndependentShadowResolution() const {
        return SupportsGraphicsQuality() && m_capabilities.api==GraphicsApi::Desktop &&
               m_capabilities.limits.fragmentTextureUnits>=18;
    }
    std::size_t ShadowStorageBytes() const;
    bool ShadowStorageLimited() const { return m_rejectedShadowLayers != 0; }
    bool SetGraphicsQuality(const GraphicsQuality&, std::string& error, glm::ivec2 outputSize = {});
    glm::ivec2 BeginMainView(glm::ivec2 output, bool allowScale);
    void EndMainView(glm::ivec2 output);
    glm::ivec2 MainViewSize() const { return m_mainViewSize; }
    const std::string& MainViewError() const { return m_mainViewError; }
    unsigned MaxMaterialAnisotropy() const { return m_maxMaterialAnisotropy; }
    bool ReserveShadowLayers(unsigned layers);
    void SetDirectionalCascadeCount(unsigned);
    JudasRender::ShadowPassCache& ShadowCache();
    std::uint64_t ShadowResourceRevision()const{return m_shadowResourceRevision;}
    std::uint64_t MeshBoundsRevision() const { return m_meshBoundsRevision; }
    VisualBounds RigidMeshBounds(MeshHandle);
    bool HasViewDependentMeshLods() const;
    bool HasResidentRelief() const { return m_reliefBytes != 0; }
    bool ShadowMeshUsesCamera(MeshHandle);
    VisualBounds ShadowSkinnedMeshBounds(MeshHandle, const std::vector<glm::mat4>&);
    bool SupportsStaticOpaqueShadowReuse(MeshHandle, const std::vector<MaterialBinding>&);
    bool ReuseShadowChart(int slot,const glm::mat4&);

    // --- Judas-owned mesh/texture resources (Milestone 9) ---
    //
    // Uploads `data` to the GPU (VAO/VBO, plus an EBO if `data.indices` is
    // non-empty) and returns a handle Application/gameplay code can hold and
    // pass to DrawMesh — the CPU-side MeshData itself is not retained after
    // this call returns; Renderer owns only the GPU-side copy from this
    // point on. See docs/ARCHITECTURE.md for the full CPU/GPU ownership
    // split (ModelLoader produces MeshData; Renderer uploads and owns the
    // GPU resource; the caller owns only the opaque handle).
    MeshHandle CreateMesh(const MeshData& data);
    // Owner-thread staged upload. The caller keeps the handle private until every
    // material map is installed; cancellation destroys it normally.
    MeshHandle BeginMeshUpload(const MeshData& data);
    bool UploadMeshMap(MeshHandle, const MeshData&, size_t material, size_t map);
    // Replaces a non-indexed mesh's vertices without changing its handle.
    // Used for a surface derived each presentation frame from simulated
    // fluid positions. Pass false for shadow invalidation only when the owner
    // supplies a separate exact caster key (or never casts shadows).
    // Independent section/override state sharing frozen geometry storage.
    MeshHandle CloneImmutableMesh(MeshHandle);
    bool UpdateMeshVertices(MeshHandle handle, const std::vector<MeshVertex>& vertices,
                            bool invalidateShadowResources = true);
    // Deforming detailed exteriors retain rest vertices and materials. Only
    // section weights and visible topology change when connections tear.
    bool UpdateMeshSkinTopology(MeshHandle,const std::vector<uint32_t>& indices,
                                const std::vector<MeshSkinVertex>&,const std::vector<MeshPrimitive>&);
    // Resident structural bindings: one component ID (or -1 for removal) per
    // physical section. Owner is in joints1.x; second weights must be zero.
    bool UpdateMeshStructuralSections(MeshHandle,const std::vector<int>&);
    void DestroyMesh(MeshHandle handle);

    // Uploads `data` as a 2D RGBA texture (linear filtering, mipmapped,
    // repeat wrapping — see docs/ARCHITECTURE.md for why these were judged
    // sufficient for one demo texture) and returns a handle. Same ownership
    // split as CreateMesh.
    TextureHandle CreateTexture(const TextureData& data,bool srgb=false);
    void DestroyTexture(TextureHandle handle);

    // Read the actual GPU payload, not a retained CPU copy. Diagnostic use on
    // the context-owning thread only; bindings and pixel-pack state are restored.
    bool ReadMeshForDiagnostics(MeshHandle handle, MeshData& outData) const;
    bool ReadTextureForDiagnostics(TextureHandle handle, TextureData& outData) const;

    // Draws any mesh created via CreateMesh with an arbitrary
    // position/rotation/scale, modulated by `tintColor` and by `texture`'s
    // sampled color — an invalid `texture` handle draws with a solid 1x1
    // white fallback texture instead (see Init), so a caller with no real
    // texture (every existing primitive) still goes through the exact same
    // shader/lighting path as a textured model, just with texColor
    // effectively 1. This is the single generalized draw path DrawBox/
    // DrawSphere are now thin wrappers over.
    void DrawMesh(MeshHandle mesh, const glm::vec3& position, const glm::quat& rotation,
                  const glm::vec3& scale, TextureHandle texture, const glm::vec3& tintColor,
                  float alpha = 1.0f,const std::vector<glm::mat4>* skin = nullptr,const std::vector<std::string>* hiddenParts=nullptr);
    void DrawMeshBound(MeshHandle mesh, const glm::vec3& position, const glm::quat& rotation,
                       const glm::vec3& scale, TextureHandle texture, const glm::vec3& tintColor,
                       float alpha, const std::vector<glm::mat4>* skin, const std::vector<std::string>* hiddenParts,
                       const std::vector<MaterialBinding>& bindings, bool bindingsStable = false);

    // Draws a box mesh: `halfExtents` sets its size along each axis (the
    // local unit cube is scaled by 2*halfExtents), `rotation` its
    // orientation. Callers pass whatever position/rotation they have —
    // Milestone 3's physics-driven cube passes values read straight from
    // PhysicsWorld::GetTransform, with no separate rendering-side motion
    // logic. Unchanged signature since Milestone 3; internally a thin
    // DrawMesh wrapper as of Milestone 9 (see above) — every existing call
    // site needed zero changes for this migration.
    void DrawBox(const glm::vec3& position, const glm::quat& rotation,
                 const glm::vec3& halfExtents, const glm::vec3& colorRgb, float alpha = 1.0f,
                 TextureHandle texture = {});

    // A small world-space transparent pass for viewing fluid through a
    // cup's ordinary solid walls. Depth is tested but not written; calls
    // must follow opaque geometry and be followed by EndTransparentPass.
    // Generic transient CPU geometry; Renderer retains/reuses its GPU buffer.
    void DrawBasicWater(const BasicWaterInstance&,double seconds);
    void DrawBasicWater(const struct BasicWaterSettings&,const glm::vec3&,const glm::quat&,double seconds);
    // Physical surface geometry with the same inexpensive optical material as
    // Basic Water. This does not replace its vertices with a prescribed plane.
    void DrawWaterSurface(MeshHandle,const struct BasicWaterSettings&,glm::vec3 up);
    void DrawGridWater(MeshHandle,const JudasWater::SurfaceField&,const BasicWaterSettings&,
                       double seconds,std::uint64_t revision);
    void FinishGridWater();
    void DrawTransientSurface(const MeshData&,const glm::vec3& tint,float alpha);
    void BeginTransparentPass();
    void EndTransparentPass();
    bool IsShadowPass() const { return m_shadowPassActive; }

    // Draws a sphere mesh of the given world-space radius. Added in
    // Milestone 5 for the spherical test world; a sphere looks identical
    // under any (single-axis) rotation, so unlike DrawBox there is no
    // rotation parameter. DrawMesh wrapper as of Milestone 9. As with any
    // transparent mesh, alpha below 1 requires BeginTransparentPass first.
    void DrawSphere(const glm::vec3& position, float radius, const glm::vec3& colorRgb,
                    float alpha = 1.0f, TextureHandle texture = {});

    void EndFrame();

    // --- Milestone 30: debug line overlay + submission statistics ---
    //
    // Draws world-space line segments unlit, depth-tested against whatever
    // the frame already drew (so a collision shape hidden behind a wall is
    // hidden), through a third small shader/VBO pair kept out of the lit
    // mesh path. Lines are uploaded per call (a debug view is rebuilt every
    // frame it is enabled; nothing is retained). Call between SetCamera and
    // EndFrame; a no-op during a shadow pass. `depthTest` false draws on
    // top of everything (the editor's gizmo handles).
    void DrawDebugLines(const std::vector<DebugLine>& lines, bool depthTest = true);

    void ResetStats() { m_stats = RenderStats{}; }
    const RenderStats& Stats() const { return m_stats; }
    StaticTraversalStats& StaticDrawStats() { return IsShadowPass() ? m_stats.staticShadow : m_stats.staticCamera; }
    StaticTraversalStats& StaticCasterStats() { return m_stats.staticCasters; }

    // --- Milestone 15: shadow mapping ---
    //
    // Renders depth-only, from one shadow-casting light's own point of
    // view, into that light's dedicated depth texture (see src/Light.h's
    // directional cascades and aligned local-source groups).
    // Call once per shadow-casting light, BEFORE the frame's normal
    // BeginFrame/SetCamera/color-pass sequence: BeginShadowPass, then the
    // SAME drawScene-style sequence of DrawMesh/DrawBox/DrawSphere calls
    // the color pass itself will issue (every mesh drawn while a shadow
    // pass is active writes depth only, through a separate minimal
    // shader — see Renderer.cpp), then EndShadowPass. `lightViewProjection`
    // is cached internally (see src/ShadowTransforms.h for how to build
    // one) and reused automatically by every subsequent NORMAL (non-
    // shadow-pass) DrawMesh call this same frame, so the color pass needs
    // no separate call to "use" this slot's shadow map — it always samples
    // whichever light-space matrix/depth texture this frame's own
    // BeginShadowPass calls most recently produced for each slot.
    void BeginShadowPass(int shadowSlot, const glm::mat4& lightViewProjection);

    // Restores normal (default framebuffer) rendering. The next
    // BeginFrame call resets the viewport back to the window's own size —
    // this does not need to do so itself.
    void EndShadowPass();
    // Makes an omitted light's old map unreachable without a GPU allocation.
    void InvalidateShadowSlot(int shadowSlot);
    bool ShadowsEnabled() const {return m_shadowsEnabled;}
    void SetShadowsEnabled(bool enabled) {m_shadowsEnabled = enabled;}

    // --- Milestone 13: UI overlay rendering ---
    //
    // A second, deliberately separate draw path from DrawMesh/DrawBox/
    // DrawSphere above: screen-space pixel coordinates (not world-space +
    // a view/projection matrix), unlit, alpha-blended, depth-test-disabled
    // — exactly what a 2D HUD/menu overlay needs and nothing the 3D path
    // already provides. Still entirely behind this class's own raw-GL
    // boundary (see docs/ARCHITECTURE.md, "Milestone 13, Text rendering")
    // — gameplay/UI code never touches OpenGL, only these calls.
    //
    // Call BeginUIFrame once after EndFrame, issue any number of
    // DrawUIRect/DrawUIText calls, then EndUIFrame before SwapBuffers.

    // Selects a font through the shared Unicode text system. DrawUIText
    // draws nothing until a font has been loaded.
    bool LoadFont(const char* path, float pixelHeight, std::string& outError);

    // Sets the screen-space pixel dimensions used to convert every
    // subsequent DrawUIRect/DrawUIText call's pixel coordinates into clip
    // space, disables depth testing (UI always draws on top, in call
    // order — no 3D occlusion concept applies here), and enables standard
    // alpha blending (source-alpha, one-minus-source-alpha) so translucent
    // panels and anti-aliased glyph edges composite correctly over
    // whatever DrawMesh/DrawBox/DrawSphere already rendered this frame.
    void BeginUIFrame(int windowWidth, int windowHeight, bool profileUI = true);

    // Draws a solid (or translucent, via colorRgba's alpha) axis-aligned
    // rectangle, `position` = top-left corner in pixels, `size` in pixels.
    // Used for menu panels/button backgrounds — no border, no rounding, no
    // texture: the minimum a pause menu actually needs (see
    // docs/ARCHITECTURE.md, "Milestone 13").
    void DrawUIRect(const glm::vec2& position, const glm::vec2& size, const glm::vec4& colorRgba);

    // Draws `text` with its top-left corner at `position` (pixels), scaled
    // relative to the selected font pixel height (`scale = 1.0` is native size).
    // Single-line only: a caller that needs multiple lines (see src/HUD.cpp,
    // src/UIWidgets.cpp) calls this once per line at its own computed Y
    // offset, using GetUITextLineHeight below — kept this simple
    // deliberately, per M13's "minimum reusable capability" instruction,
    // rather than teaching this one call about line-wrapping/alignment.
    // No-op (draws nothing) if LoadFont was never called or failed.
    void DrawUIText(const std::string& text, const glm::vec2& position, float scale,
                     const glm::vec4& colorRgba);

    // The pixel width/height `text` would occupy if drawn via DrawUIText at
    // the same `scale` — used by menu layout (centering button labels,
    // sizing button backgrounds to fit their text) and HUD layout. Returns
    // (0, 0) if no font is loaded.
    glm::vec2 MeasureUIText(const std::string& text, float scale) const;

    // The font's own recommended baseline-to-baseline distance at `scale`
    // — what a caller drawing several DrawUIText lines should advance Y by
    // between them. Returns 0 if no font is loaded.
    float GetUITextLineHeight(float scale) const;

    // Re-enables depth testing (so the next frame's 3D draws behave
    // exactly as before UI rendering existed) and disables blending. Call
    // once after the last DrawUIRect/DrawUIText this frame, before
    // SwapBuffers.
    void EndUIFrame();
    void SetUIClip(glm::vec2 position,glm::vec2 size);
    void ClearUIClip();
    void DrawUIMap(glm::vec2 position,glm::vec2 size,TextureHandle texture,glm::vec4 tint,
                   glm::vec2 origin,glm::vec2 right,glm::vec2 down,bool circular);
    void DrawUIImage(glm::vec2 position,glm::vec2 size,TextureHandle texture,glm::vec4 tint,bool fit,bool flipVertical=false);
    bool SelectUIFont(const std::string& path,std::string& error);
    std::shared_ptr<const TextFont> DefaultTextFont()const{return m_defaultTextFont;}
    void SelectTextFonts(std::vector<std::shared_ptr<const TextFont>> fonts);
    std::shared_ptr<const TextLayout> LayoutText(const std::string&,const TextOptions&) const;
    void DrawTextLayout(const TextLayout&,glm::vec2 position,glm::vec4 tint);
    void ResetProjectText();
    TextCacheStats TextStats()const{return m_textEngine.Stats();}
    size_t TextAtlasBytes()const{return m_textPages.size()*1024*1024*4;}
    unsigned TextAtlasGeneration()const{return m_textAtlasGeneration;}
    unsigned UIDrawCalls()const{return m_uiDrawCalls;}

    // Reads back the current color buffer as tightly-packed 8-bit RGB rows,
    // top row first (`glReadPixels` itself returns bottom row first — this
    // flips it, since that's what every common image format/library
    // expects). Developer tooling only (see src/TestHarness.h); nothing
    // in the normal game loop calls this; it exists so the engine's actual
    // rendered output can be inspected without a way to see the window.
    void CaptureFrame(int width, int height, std::vector<unsigned char>& outRgbPixels) const;

private:
    GraphicsCapabilities m_capabilities;
    bool CompileShader(GLenum type, const char* source, GLuint& result, bool solid=false) const;
    struct WeatherGPU {
        struct Scratch { GLuint framebuffer=0,colour=0,depth=0;int width=0,height=0,cloudWidth=0,cloudHeight=0;std::uint64_t used=0; };
        std::vector<Scratch> targets;std::uint64_t targetClock=0;
        GLuint clouds=0,composite=0,precipitation=0,vao=0,noise=0;
        GLuint framebuffer=0,colour=0,depth=0,shelterTexture=0;
        int width=0,height=0,cloudWidth=0,cloudHeight=0;
        bool enabled=false,failed=false,radial=false,sheltered=false;
        unsigned quality=1,steps=0,particles=0,allocations=0; std::string error;
        glm::vec3 eye{0},up{0,1,0},east{1,0,0},north{0,0,-1},wind{0},noisePhase{0},particlePhase{0};
        glm::vec3 tornado{0},tornadoUp{0,1,0},lightning{0};
        glm::vec3 shelterCenter{0},shelterUp{0,1,0},shelterRight{1,0,0},shelterForward{0,0,-1};
        glm::dvec3 absoluteEye{0},shelterAbsolute{0}; double absoluteTime=0;
        float altitude=0,radius=0,coverage=0,density=0,base=1000,thickness=1200,rain=0,snow=0,fog=0;
        float tornadoStrength=0,tornadoRadius=25,tornadoHeight=500,flash=0,time=0,shelterExtent=32;
        std::array<float,256> shelterHeights{};
    } m_weather;
    glm::vec3 m_weatherSun{.3f,.8f,.2f},m_weatherSunColour{1};
    glm::vec3 m_weatherAmbient{.25f,.28f,.32f},m_weatherBackground{.08f,.09f,.11f};
    bool InitWeather();
    bool ResizeWeather(int width,int height,int cloudWidth,int cloudHeight);
    void WeatherUniforms(GLuint program);
    void ShutdownWeather();
    struct ProfileQuery {unsigned begin=0,end=0;std::uint64_t frame=0,record=0;bool pending=false,ended=false;};
    std::array<ProfileQuery,128> m_profileQueries{};
    bool m_profileQueriesReady=false;
    unsigned m_profileShadow=0,m_profileUI=0;

    // One GPU-resident mesh: a VAO/VBO pair, an optional EBO (0 if the mesh
    // is drawn non-indexed — see MeshData's own convention), and enough
    // count/type information to issue the right draw call.
    struct ReliefPatch { GLuint buffer=0,sampler=0;
        GLsizei count=0;
        GLuint texture=0;
        unsigned first=0,inputCount=0,level=0;
        std::size_t bytes=0;
        std::uint64_t lastFrame=0;
        float scale=0;
        glm::vec4 uv{}; };
    GLuint m_reliefProgram=0;
    unsigned m_activeReliefLevel=0;
    int m_reliefViewportHeight=1;
    std::uint64_t m_reliefFrame=0;
    std::size_t m_reliefBytes=0,m_reliefPeak=0;
    bool ReserveRelief(std::size_t);
    void ReleaseRelief(const ReliefPatch&);
    struct GpuMesh {
        std::vector<ReliefPatch> relief;
        struct Boundary { std::array<float,512> edges{};unsigned faces=0; };
        std::shared_ptr<Boundary> boundary;
        unsigned generation=0;
        std::shared_ptr<const int> geometryLease;
        GLuint vao = 0;
        GLuint vbo = 0,skinVbo=0;
        GLuint ebo = 0;          // 0 if non-indexed
        // Zero-based offsets in a shared geometry page. A zero page handle
        // denotes ordinary, individually allocated storage.
        unsigned geometryPage=0, firstIndex=0;
        GLint baseVertex=0;
        GLsizei vertexCount = 0;  // used when ebo == 0 (glDrawArrays)
        GLsizei indexCount = 0;   // used when ebo != 0 (glDrawElements)
        bool alive = false;
        bool mutableVertices = false;
        bool gridWater = false; // private, non-casting, both streams may resize
        VisualBounds bounds;
        std::vector<glm::mat4> restSkin;
        std::vector<MeshSkinVertex> partOrientation;
        std::vector<std::vector<MeshSkinVertex>> structuralOrientations;
        bool structuralEligible=false;
        std::vector<int> structuralSections; // padded to ivec4, empty for ordinary skins
        std::vector<MeshPrimitive> primitives;
        std::vector<MeshLod> lods;float lodPixels=1;
        std::vector<MaterialHandle> materials;
    };
    struct GpuTarget { GLuint framebuffer = 0, depth = 0; TextureHandle color; int width = 0, height = 0; };
    std::vector<GpuTarget> m_targets;
    RenderTargetHandle m_activeTarget;
    RenderTargetHandle m_scaledMainView;
    glm::ivec2 m_mainViewSize{}, m_failedMainViewSize{};
    bool m_mainViewScaling = false;
    std::string m_mainViewError;
    void ReplaceMainViewTarget(RenderTargetHandle replacement);
    static glm::ivec2 ScaledMainViewSize(glm::ivec2 output, float scale);
    GLint m_savedDrawFramebuffer = 0, m_savedReadFramebuffer = 0;
    GLint m_savedViewport[4] = {0, 0, 0, 0};
    CategoryMask m_savedRenderMask=kAllCategories;
    unsigned m_savedRenderLayer=0;
    glm::mat4 m_savedView{1.0f}, m_savedProjection{1.0f};

    struct GpuTexture {
        unsigned generation=0;
        GLuint textureId = 0;
        int width=0,height=0;
        std::size_t uploadedBytes = 0;  // base-level RGBA payload, excluding generated mipmaps
        bool alive = false,sceneLinear=false,srgb=false,renderTarget=false;
        TextureStorage storage=TextureStorage::Rgba8;unsigned mipCount=1;
        TextureHandle colourView;
    };

    // Transient GPU pages have their own exact Terrain V2 caster revisions.
    // Residency/eviction alone does not change the depth they produce.
    friend class TerrainV2::RenderPages;
    class ScopedTerrainResources {
    public:
        explicit ScopedTerrainResources(Renderer&);
        ~ScopedTerrainResources();
        ScopedTerrainResources(const ScopedTerrainResources&)=delete;
        ScopedTerrainResources& operator=(const ScopedTerrainResources&)=delete;
    private:
        Renderer& renderer;
        bool previous;
    };
    void TraceResourceOperation(ResourceTracePoint point, unsigned int handle = 0, std::size_t bytes = 0,
                                bool trackGeometry = true) const;
    ResourceTrace m_resourceTrace;
    mutable std::uint64_t m_shadowResourceRevision=0;
    mutable std::uint64_t m_meshBoundsRevision=0;

    friend class JudasWater::WorldSystem;
    bool UpdateGridWaterMesh(MeshHandle&, const MeshData&);
    MeshHandle InstallMesh(GpuMesh&&);
    GpuMesh* GetMesh(MeshHandle handle);
    GLuint ResolveTexture(TextureHandle handle) const;

    std::vector<unsigned> m_freeMeshes,m_freeTextures,m_freeMaterials;
    struct SpriteDraw {SpriteSettings settings;glm::vec3 position,scale;glm::quat rotation;TextureHandle texture;glm::vec4 tint;std::uint64_t identity;unsigned layer;};
    std::vector<SpriteDraw> m_spriteDraws;
    MeshHandle m_spriteQuad;
    std::array<MaterialHandle,2> m_spriteMaterials{};
    float m_spritePixelGrid=0;
    float m_savedPixelGrid=0;
    bool ValidTexture(TextureHandle h)const{return h.IsValid()&&h.id<m_textures.size()&&m_textures[h.id].alive&&h.generation==m_textures[h.id].generation;}
    bool ValidMaterial(MaterialHandle h)const{return h.IsValid()&&h.id<m_materials.size()&&m_materials[h.id].alive&&h.generation==m_materials[h.id].generation;}
    TextureHandle InstallTexture(GpuTexture);
    std::vector<GpuMesh> m_meshes;
    std::vector<GpuTexture> m_textures;
    bool m_shadowsEnabled=true,m_allowBlockCompression=true;

    struct SharedMaterialImage {TextureHandle texture;size_t users=0;};
    std::map<std::string,SharedMaterialImage> m_materialImages;
    std::pair<TextureHandle,std::string> AcquireMaterialImage(const TextureData&,bool srgb);
    void ReleaseMaterialImage(TextureHandle,const std::string&);
    struct GpuMaterial {std::array<std::string,6> imageKeys;unsigned generation=0;bool alive=false;MaterialDefinition definition;std::array<TextureHandle,6> textures;std::array<GLuint,6> samplers{};};
    void PrepareReliefProgram(const MaterialDefinition&);
    ReliefPatch* ResolveRelief(MeshHandle,GpuMesh*,const GpuMaterial*,const MaterialOverride&,unsigned,unsigned,unsigned);
    GLuint MaterialMapSampler(const GpuMaterial*, unsigned map, TextureHandle, bool eligible);
    std::map<std::pair<int,int>,GLuint> m_anisotropicSamplers;
    unsigned m_maxMaterialAnisotropy=1;
    struct GpuEnvironment {bool alive=false;GLuint diffuse=0,specular=0,brdf=0;unsigned levels=0;std::size_t bytes=0;};
    std::vector<GpuMaterial> m_materials;std::vector<GpuEnvironment> m_environments;
    std::vector<MaterialBinding> m_materialBindings;
    MaterialDefinition m_fallbackMaterial;
    // Uniform locations belong to a linked program, even when both
    // fragments use the same source and vertex stage.
    std::array<std::map<std::string,GLint,std::less<>>,2> m_materialUniforms;
    template<class Write> void SetMeshGlobals(Write&& write);
    GLuint ColourProgram(bool solid) const { return solid ? m_solidProgram : m_shaderProgram; }
    GLint MaterialUniform(const char* name, bool solid=false);
    std::array<JudasRender::MaterialUniformCache,2> m_materialUniformState;
    void InvalidateMaterialUniformState() { for(auto& state:m_materialUniformState)state.Invalidate(); }
    TextureHandle ColourTexture(TextureHandle);
    bool m_terrainMaterial=false;
    TextureHandle m_terrainWeights;
    glm::vec4 m_terrainWeightRect{0,0,1,1};
    std::array<TextureHandle,4> m_terrainLayers;
    std::array<glm::vec3,4> m_terrainColours;
    glm::mat4 m_terrainFromWorld{1};
    TerrainV2::MaterialDetail m_terrainDetail;
    TextureHandle m_terrainNormal;
    void BindTerrainMaterial();
    void BindTerrainGeometry(bool shadow);
    bool m_terrainGrid=false, m_terrainPreparedPage=false;
    TextureHandle m_terrainHeights;
    glm::vec4 m_terrainSampleRect{},m_terrainEdgeStrides{};
    glm::vec2 m_terrainDimensions{}, m_terrainGridCells{};
    glm::vec2 m_terrainCoverage{0,1};
    float m_terrainSpacing=1;
    std::map<std::pair<unsigned,unsigned>,MeshHandle> m_terrainGrids;
    void BindMaterial(const GpuMaterial*,const MaterialBinding&,TextureHandle,const glm::vec3&,float,bool shadow,bool solid);
    void BeginLinearPass(int width,int height);
    void ResolveLinearPass(bool sceneLinear=false);
    void ShutdownAppearance();
    bool m_linearRendering=false,m_linearPass=false,m_environmentBackground=false;
    std::optional<DiffuseProbe> m_diffuseProbe;
    struct RoomBinding {
        EnvironmentHandle map{};
        glm::vec3 centre{}, halfSize{1};
        float blend=0, intensity=1;
    };
    std::array<RoomBinding,2> m_rooms{};
    float m_exposure=1,m_environmentIntensity=1;glm::quat m_environmentRotation{1,0,0,0};EnvironmentHandle m_environment;
    struct LinearTarget {GLuint fbo=0,color=0,depth=0;int width=0,height=0;};
    std::vector<LinearTarget> m_linearTargets;
    // BeginRenderTarget may temporarily interrupt the main HDR pass. Its
    // scratch chart remains owned and must not be reused or evicted by the
    // offscreen pass, including when both views have identical dimensions.
    struct SuspendedLinearPass {
        bool active = false;
        LinearTarget target;
        GLint outputFramebuffer = 0;
    } m_suspendedLinearPass;
    GLuint m_hdrFbo=0,m_hdrColor=0,m_hdrDepth=0,m_outputProgram=0,m_outputVao=0;
    GLint m_outputFramebuffer=0;int m_hdrWidth=0,m_hdrHeight=0;unsigned m_textureUnitLimit=0;
    struct BlendDraw {MeshHandle mesh;glm::vec3 position,scale,tint;glm::quat rotation;TextureHandle texture;float alpha;std::vector<glm::mat4> skin;std::vector<MaterialBinding> materials;float depth;unsigned layer;std::vector<std::string> hiddenParts;};
    std::vector<BlendDraw> m_blendDraws;bool m_flushingBlends=false;
    GLuint m_waterVolumeTexture=0;
    unsigned m_waterVolumeCapacity=0;
    std::vector<glm::vec4> m_waterVolumeRows;
    GLuint m_shaderProgram = 0, m_solidProgram = 0;

    MeshHandle m_cubeMesh;
    MeshHandle m_transientSurface;
    MeshHandle m_oceanMesh;
    MeshHandle m_basicWaterMesh; // lazily allocated shared bounded grid
    MeshHandle m_sphereMesh;
    TextureHandle m_whiteTexture;  // 1x1 white pixel — the "no real texture" fallback, see DrawMesh

    GLuint m_poseBuffer=0,m_poseTexture=0;
    void UploadPosePalette(const std::vector<glm::mat4>&);
    void UploadStructuralSections(const GpuMesh&,bool shadow,bool solid=false);
    RenderLightGrid m_lightGrid;
    GLuint m_lightTexture=0,m_instanceBuffer=0,m_shadowArray=0,m_directionalShadowArray=0,m_pointShadowView=0;
    bool AllocateShadowLayers(unsigned layers, const GraphicsQuality&, bool preserve);
    GraphicsQuality m_graphicsQuality;
    unsigned m_lightTextureRows=0,m_shadowLayers=0;
    unsigned m_rejectedShadowLayers=0;
    GLint m_uShadowInstanced=-1;
    bool m_batchingEnabled=true,m_collectingBatch=false,m_submittingBatch=false;
    using Instance=JudasRender::MeshInstance;
    std::unique_ptr<JudasRender::RendererInfrastructure> m_render;
    // Vulkan-native shadow and mesh passes (render/NativeMeshPass.inl). Null on
    // OpenGL, where DrawMesh/BindMaterial/EndMeshBatch issue the draws.
    struct NativeMeshPass;
    std::unique_ptr<NativeMeshPass> m_nativeMesh;
    bool m_nativeTransparent=false; // inside Begin/EndTransparentPass
    bool InitNativeMeshPass();
    void NativeBeginShadowPass(int slot,const glm::mat4& lightViewProjection);
    bool NativeBindMaterial(const GpuMaterial*,const MaterialBinding&,TextureHandle,float alpha,bool shadow);
    void NativeBindTerrainMaterial();
    void NativeBindTerrainGeometry(bool shadow);
    template<class MaterialAt,class BindingAt,class AlphaAt>
    void NativeSubmitMesh(GpuMesh&,const std::vector<MeshPrimitive>&,unsigned lod,const glm::mat4& model,
                          const std::vector<glm::mat4>& palette,TextureHandle,const glm::vec3& tint,float alpha,
                          const std::vector<std::string>* hiddenParts,MaterialAt&&,BindingAt&&,AlphaAt&&);
    unsigned m_activeInstances=0,m_activeBatchLod=0;bool m_activeBatchReversed=false, m_activeBatchSolid=false;float m_meshLodMultiplier=1;
    void QueueMeshInstance(MeshHandle,TextureHandle,const glm::mat4&,glm::vec4,unsigned lod,unsigned reliefLevel,
                           float shadowAlpha, const std::vector<MaterialBinding>&, bool bindingsStable);

    GLint m_shadowSavedFramebuffer=0;glm::ivec4 m_shadowSavedViewport{0};
    CategoryMask m_renderMask=kAllCategories;
    unsigned m_renderLayer=0;
    Frustum m_frustum;
    bool m_cullingEnabled=true;
    glm::mat4 m_view{1.0f};
    glm::mat4 m_projection{1.0f};

    // --- Milestone 15: shadow mapping state ---
    //
    // One depth-only shader (separate from the main lit-mesh shader and
    // the UI shader — see Renderer.cpp) plus one FBO/depth-texture pair
    // PER shadow slot (kShadowMapCount, src/Light.h) — created once in
    // Init, reused every frame, never allocated/freed per-draw or per-
    // light. `m_shadowLightSpaceMatrix` is cached by BeginShadowPass and
    // read by every subsequent normal-mode DrawMesh call this same frame
    // (see DrawMesh's own comment).
    std::array<bool,kShadowMapCount> m_shadowContentValid{};
    GLuint m_shadowShaderProgram = 0;
    GLint m_uShadowModel = -1,m_uShadowSkinned=-1,m_uShadowBones=-1,m_uShadowStructuralSkin=-1,m_uShadowStructuralSections=-1;
    GLint m_uShadowLightViewProj = -1;
    GLuint m_shadowFbo[kShadowMapCount] = {0, 0, 0};
    glm::mat4 m_shadowLightSpaceMatrix[kShadowMapCount] = {glm::mat4(1.0f), glm::mat4(1.0f),
                                                            glm::mat4(1.0f)};
    bool m_shadowPassActive = false;
    int m_currentShadowSlot = -1;

    // --- Milestone 13: UI overlay state ---
    GLuint m_uiShaderProgram = 0;
    GLuint m_textVao=0,m_textVbo=0;
    GLint m_uiUTextVertices=-1;
    GLuint m_uiQuadVao = 0;
    GLuint m_uiQuadVbo = 0;
    GLint m_uiUScreenSize = -1;
    GLint m_uiUPosition = -1;
    GLint m_uiUSize = -1;
    GLint m_uiUColor = -1;
    GLint m_uiUTexture = -1;
    GLint m_uiUSceneLinear = -1, m_uiUExposure = -1;
    GLint m_uiUUVOffset = -1;
    GLint m_uiUMapMode = -1, m_uiUMapCross = -1;
    GLint m_uiUUVScale = -1;
    glm::vec2 m_uiScreenSize{0.0f, 0.0f};
    unsigned m_uiDrawCalls=0;

    // --- Milestone 30: debug lines + stats ---
    GLuint m_debugShaderProgram = 0;
    GLuint m_debugVao = 0;
    GLuint m_debugVbo = 0;
    GLint m_debugUViewProjection = -1;
    RenderStats m_stats;

    mutable TextEngine m_textEngine;
    std::map<std::string,std::shared_ptr<const TextFont>> m_uiFonts;
    std::string m_defaultUIFont;
    std::vector<std::shared_ptr<const TextFont>> m_textFonts;
    std::shared_ptr<const TextFont> m_defaultTextFont;
    struct TextPage {TextureHandle texture;int x=1,y=1,row=0;};
    struct AtlasGlyph {unsigned page;int x,y;TextRaster raster;};
    std::vector<TextPage> m_textPages;
    std::map<std::string,AtlasGlyph> m_atlasGlyphs;
    unsigned m_textAtlasGeneration=1;
    float m_fontPixelHeight=48;
    bool m_fontLoaded=false;
};

// Coarse timestamp intervals may nest; Renderer owns every GL query.
class RendererProfileScope {
public:
    RendererProfileScope(Renderer& r,const char* pass,std::uint64_t camera=0):renderer(r),token(pass ? r.BeginProfilePass(pass,camera) : 0){}
    ~RendererProfileScope(){End();}
    void End(){if(token){renderer.EndProfilePass(token);token=0;}}
private:Renderer& renderer;unsigned token;
};
