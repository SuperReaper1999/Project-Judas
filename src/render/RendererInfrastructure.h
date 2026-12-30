#pragma once
// Private coordinator state. Public Renderer users do not depend on individual
// implementation owners: changing a particle/stream/shader owner need not
// recompile physics, gameplay or editor translation units that use Renderer.
#include "../MeshData.h"
#include <unordered_map>
#include "ParticlePass.h"
#include "RenderTypes.h"
#include "StreamArena.h"
#include "GeometryPages.h"
#include "SubmissionQueue.h"
#include "ViewUniforms.h"
#include "GpuParticlePass.h"
#include "WaterPass.h"
#include "ShadowPassCache.h"
#include "SkinnedBoundsCache.h"
#include "PoseUploadCache.h"
#include "../lighting/LightLists.h"
#include "../PerformanceProfiler.h"
#include <cstdlib>
#include <array>

namespace JudasRender {
// Opt-in aggregate diagnostics avoid a profiler event for every primitive.
// Elapsed GL-call time includes driver waits; it is not GPU execution time.
struct SubmissionTimings {
    bool enabled=false;
    std::array<std::uint64_t,2> material{},draw{},calls{},queue{};
    void Begin() {
        Publish(); // Auxiliary work can precede the display's BeginFrame.
        const auto* flag=std::getenv("JUDAS_PROFILE_RENDER_DETAIL");
        enabled=PerformanceProfiler::Get().Active()&&flag&&flag[0]=='1'&&flag[1]=='\0';
    }
    std::uint64_t Start() const { return enabled?PerformanceProfiler::Now():0; }
    void Queue(std::uint64_t start,bool shadow) { if(start)queue[shadow]+=PerformanceProfiler::Now()-start; }
    void Material(std::uint64_t start,bool shadow) { if(start)material[shadow]+=PerformanceProfiler::Now()-start; }
    void Draw(std::uint64_t start,bool shadow) { if(start){draw[shadow]+=PerformanceProfiler::Now()-start;++calls[shadow];} }
    void Publish() {
        if(enabled&&(calls[0]||calls[1])) {
            JUDAS_PROFILE_COUNTER("Colour instance queue CPU elapsed ms",double(queue[0])*1e-6,ProfileCounterMode::Sum);
            JUDAS_PROFILE_COUNTER("Shadow instance queue CPU elapsed ms",double(queue[1])*1e-6,ProfileCounterMode::Sum);
            JUDAS_PROFILE_COUNTER("Colour material binding CPU elapsed ms",double(material[0])*1e-6,ProfileCounterMode::Sum);
            JUDAS_PROFILE_COUNTER("Shadow material binding CPU elapsed ms",double(material[1])*1e-6,ProfileCounterMode::Sum);
            JUDAS_PROFILE_COUNTER("Colour GL draw CPU elapsed ms",double(draw[0])*1e-6,ProfileCounterMode::Sum);
            JUDAS_PROFILE_COUNTER("Shadow GL draw CPU elapsed ms",double(draw[1])*1e-6,ProfileCounterMode::Sum);
            JUDAS_PROFILE_COUNTER("Timed colour primitive draws",double(calls[0]),ProfileCounterMode::Sum);
            JUDAS_PROFILE_COUNTER("Timed shadow primitive draws",double(calls[1]),ProfileCounterMode::Sum);
        }
        material={};draw={};calls={};queue={};
    }
};
struct RendererInfrastructure {
    // Lifetime belongs to this renderer. History is only a detail preference,
    // never a visibility decision or a source of authoritative geometry.
    struct DetailHistory { unsigned level; std::uint64_t frame; };
    std::unordered_map<std::uint64_t,DetailHistory> cameraTiers;
    std::unordered_map<unsigned,unsigned> curved;
    std::uint64_t primitiveId=0,detailFrame=0;
    int detailWidth=0;
    MeshHandle tube,cappedTube,dome;

    // Owned by the uploaded source mesh, also used by immutable scene batches.
    struct FilteredDeck { MeshHandle mesh; std::vector<MaterialBinding> bindings; };
    std::unordered_map<unsigned,FilteredDeck> filteredDecks;
    struct SkinDetail { unsigned baseCount; MeshLod shadow, camera; };
    std::unordered_map<unsigned,SkinDetail> skinDetails;
    struct WaterPatch { MeshHandle mesh; std::vector<glm::vec2> shape; };
    std::vector<WaterPatch> waterPatches;
    std::uint64_t reliefSweep=0;
    // Resolve these once per linked program. A dense view can otherwise
    // repeat six name lookups for every depth and colour draw.
    struct MeshLocations {
        GLint model=-1, normal=-1, colour=-1, instanced=-1, skinned=-1;
        GLint structuralSkin=-1, structuralSections=-1, instanceFactors=-1;
    };
    std::array<MeshLocations,2> meshLocations;
    GLuint uiMapSampler = 0;
    SubmissionTimings submissionTimings;
    bool coalesceOpaqueShadow=true;
    SubmissionQueue submission;
    std::vector<MeshInstance> depthInstances;
    glm::mat4 singleShadowModel{1.f};
    struct SurfaceInstance { MeshInstance instance; glm::vec4 base; glm::vec2 surface; };
    std::vector<SurfaceInstance> surfaceInstances;
    StreamArena instanceArena;
    GeometryPages geometry;
    std::vector<std::byte> distantUpload;
    DistantRun distantRun;
    ViewUniforms viewUniforms;
    ParticlePass particlePass;
    GpuParticlePass gpuParticlePass;
    WaterPass waterPass;
    ShadowPassCache shadowCache;
    SkinnedBoundsCache skinnedBounds;
    PoseUploadCache poseUploads;
    struct PoseStorage { GLuint buffer=0, texture=0; };
    std::array<PoseStorage, PoseUploadCache::Slots> poseStorage{};
    JudasLighting::LightLists lightLists;
    bool lightStorageReady=false,lightStorageUnavailable=false,lightStorageVariant=false;
    bool persistentUploads=true, orderedInstances=false, trackShadowResources=true;
};
} // namespace JudasRender
