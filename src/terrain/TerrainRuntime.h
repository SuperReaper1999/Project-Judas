#pragma once
#include "JobSystem.h"
#include "PhysicsWorld.h"
#include "Renderer.h"
#include "TerrainBrush.h"
#include "TerrainLod.h"
#include "TerrainLodTransition.h"
#include "TerrainPersistence.h"
#include "TerrainPreparation.h"
#include "TerrainRenderPages.h"
#include "TerrainSolid.h"
#include "TerrainSource.h"
#include "TerrainStatus.h"
#include <map>
#include <memory>
#include <set>
#include <unordered_set>

class RuntimeWorld;
namespace RoadSpline { struct Bend; struct Profile; }
struct CollisionAsset;
struct SceneObject;
struct PlanetView;
namespace JudasLighting { struct ShadowCaster; }
namespace TerrainV2 {
// World-thread owner. Jobs capture immutable source/results, never this object
// or a live world. The existing RuntimeTerrain participant owns its lifetime,
// regional suspension, native-before-publication restore and save boundary.
class Runtime {
  public:
    void ReleaseGraphics();
    Runtime(RuntimeWorld &, uint64_t owner);
    ~Runtime();
    bool SetRoad(const std::vector<glm::vec3>&, float, std::string&, const std::vector<float>& banks={}, RoadLayout layout=RoadLayout::Strip,
                 Runtime* bed=nullptr,
                 Runtime* neighbour=nullptr, float shoulder=2, float clearance=.15f);
    bool Create(Source, std::string &);
    bool Install(PreparedAsset &, std::string &);
    bool Brush(glm::vec3 worldPoint, const Edit &, std::string &);
    bool Surface(glm::vec3 worldPoint, const SurfaceBrush &, std::string &, Runtime *other=nullptr);
    bool ConnectedSurface(glm::vec3, const SurfaceBrush &, const std::vector<Runtime *> &,
                          std::string &, bool &busy);
    void Advance();
    void Wait();
    void Draw(Renderer &) const;
    void AppendShadowCasters(std::vector<JudasLighting::ShadowCaster> &) const;
    bool Capture(std::string &, std::string &) const;
    bool Restore(const std::string &, std::string &, bool asynchronous);
    const RuntimeTerrainStatus &State() const;
    size_t PayloadBytes() const;
    bool Owns(BodyHandle) const;
    std::string ContactSurface(glm::vec3 point) const;
    std::vector<BodyHandle> Bodies() const;
    SolidSnapshot Solid() const;
    void AppendPlanetAnchors(glm::dvec3 target, std::map<uint64_t,glm::vec3> &,
                             std::vector<std::pair<BodyHandle,glm::vec3>> &) const;
    void Synchronize();
    void PrepareViews(const std::vector<PlanetView> &, glm::dvec3 origin, float seconds = 0, float visualBias = 1);
    void BindAsset(std::string id, std::string fingerprint);

  private:
    struct Work : Preparation {
        bool replaceAll = false;
        std::string baseAsset, baseFingerprint;
        RasterChanges raster;
        bool preservePresentation = false;
        std::optional<glm::uvec4> changedSamples;
        std::vector<ChunkKey> changedMeshes;
    };
    struct Resident {
        PreparedChunk geometry;
        size_t triangles = 0;
        BodyHandle body;
    };
    RuntimeWorld &world;
    uint64_t owner;
    std::string roadRecipe;
    mutable MeshHandle roadMesh;
    mutable TextureHandle roadMarkings;
    float roadWidth = 0;
    size_t roadJunctionVertices = 0;
    RoadLayout roadLayout = RoadLayout::Strip;
    std::shared_ptr<const Source> source;
    std::shared_ptr<GeometryCache> geometryCache;
    std::shared_ptr<Work> pending;
    JobHandle job;
    std::map<ChunkKey, Resident> chunks;
    std::unordered_set<unsigned> bodyIds;
    uint64_t geometryRevision = 0;
    uint64_t boundPlanet = 0;
    bool bindingPublished = false;
    std::shared_ptr<const void> geometryEpoch;
    mutable RuntimeTerrainStatus status;
    size_t residentPayloadBytes = 0;
    std::string baseAsset, baseFingerprint;
    RasterChanges raster;
    mutable RenderPages renderPages;
    std::set<std::string> materialDemand;
    bool materialDemandActive = false;
    std::shared_ptr<const HeightLod> lod;
    std::shared_ptr<const NavigationData> navigation;
    bool navigationInstalled = false;
    LodTransition drawPatches;
    // A committed source incarnation and bounded finest-chunk edit stamps.
    uint64_t shadowSourceRevision = 0, shadowEditRevision = 0;
    std::vector<uint64_t> shadowSampleRevisions, shadowMeshRevisions;
    struct GridDraw {
        RenderPageKey key;
        VisualBounds bounds;
        glm::vec3 position;
        glm::vec2 coverage;
        unsigned cells, cellsZ, firstX, firstZ;
        float stride, width, depth, minimum, maximum;
    };
    const SceneObject *Definition() const;
    const SceneObject *DrawDefinition() const;
    template<class Grid, class Mesh>
    void VisitDraws(const SceneObject &, Grid, Mesh) const;
    uint64_t ShadowPageRevision(const GridDraw &) const;
    BodyHandle Seed() const;
    bool Submit(std::shared_ptr<const Source>, std::vector<ChunkKey>, std::string &,
                bool replaceAll = false);
    bool ValidateSubmission(const Source &, std::string &) const;
    struct SurfaceEdit {
        Runtime *tile;
        std::shared_ptr<Source> next; // null reserves a read-only participant until publication
        std::vector<ChunkKey> dirty;
    };
    struct Participant {
        Runtime *tile; // world-thread only, detached as a group on any member's destruction
        glm::vec3 offset;
        bool enabled;
    };
    using SurfaceGroup = std::vector<Participant>;
    std::shared_ptr<const SurfaceGroup> group;
    bool SubmitGroup(std::vector<SurfaceEdit> &, std::string &);
    void FinishGroup(const std::string &);
    void FinishEdit(std::string error);
    bool Stage(std::vector<BodyHandle>&,std::string&);
    void Rollback(const std::vector<BodyHandle>&);
    void Commit(const std::vector<BodyHandle>&);
    bool Publish(std::string &);
    bool GradeBed(const RoadSpline::Bend&, const RoadSpline::Profile&, glm::vec3 origin, Runtime*, float, float, std::string&);
    bool SubmitPair(Runtime&, std::shared_ptr<Source>, std::vector<ChunkKey>, std::shared_ptr<Source>, std::vector<ChunkKey>, std::string&);
    bool SubmitSurface(std::shared_ptr<Source>,std::vector<ChunkKey>,std::string&);
    void CommitPresentation();
    void SyncMaterialDemand(bool sourceChanged = false);
};
} // namespace TerrainV2
