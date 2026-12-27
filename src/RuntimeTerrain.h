#pragma once
#include "terrain/TerrainBrush.h"
#include "terrain/TerrainSource.h"
#include "PhysicsHandles.h"
#include "Renderer.h"
#include <map>
class RuntimeWorld;
struct CollisionAsset;
#include "terrain/TerrainStatus.h"
namespace TerrainV2 { struct Source; struct SolidSnapshot; struct PreparedAsset; class Runtime; }
struct PlanetView;
namespace JudasLighting { struct ShadowCaster; }
// Optional world-owned mutable instances. Workers own immutable copies only.
// Pending work never replaces the last committed collision/navigation/mesh.
class RuntimeTerrain {
public:
 explicit RuntimeTerrain(RuntimeWorld&);~RuntimeTerrain();
 bool SetRoad(uint64_t,const std::vector<glm::vec3>&,float,std::string&,const TerrainV2::RoadGrade* grade=nullptr,
              const std::vector<float>& banks={}, TerrainV2::RoadLayout layout=TerrainV2::RoadLayout::Strip);
 bool CreateLandscape(uint64_t,TerrainV2::Source,std::string&);
 bool CreateAsset(uint64_t,const std::string&,std::string&);
 bool InstallPrepared(uint64_t,TerrainV2::PreparedAsset&,std::string&);
 uint64_t OwnerOf(BodyHandle)const;
 std::string ContactSurface(BodyHandle,glm::vec3)const;
 bool OwnsGenerated(BodyHandle)const;
 bool IsLandscape(uint64_t id)const;
 void AppendPlanetAnchors(glm::dvec3 target, std::map<uint64_t,glm::vec3> &,
                             std::vector<std::pair<BodyHandle,glm::vec3>> &) const;
 void Synchronize();
 bool HasLandscapes()const;
 void PrepareViews(const std::vector<PlanetView>&,glm::dvec3 origin,float seconds=0,float visualBias=1);
 std::vector<BodyHandle> Bodies(uint64_t id)const;
 std::vector<TerrainV2::SolidSnapshot> Solids(glm::vec3 minimum,glm::vec3 maximum)const;
 bool Brush(uint64_t,glm::vec3 worldPoint,const TerrainV2::Edit&,std::string&);
 bool Surface(uint64_t,glm::vec3 worldPoint,const TerrainV2::SurfaceBrush&,std::string&,bool* busy=nullptr);
 const RuntimeTerrainStatus* Status(uint64_t)const;
 // Source, LOD, sample overrides, mesh and collision/BVH payload; not allocator
 // overhead, physics-world storage or GPU residency. Cached at publication.
 size_t LandscapePayloadBytes(uint64_t)const;
 bool Has(uint64_t)const;bool ReadyToSave()const;
 void ReleaseGraphics();
 void Advance();void Remove(uint64_t);void Draw(Renderer&)const;
 void AppendShadowCasters(std::vector<JudasLighting::ShadowCaster>&)const;
 bool Wait(uint64_t,std::string&);
 bool Capture(uint64_t,std::string&,std::string&)const;
 bool Restore(uint64_t,const std::string&,std::string&,bool asynchronous=false);
 std::vector<uint64_t> Owners()const;
private:
 struct Record {std::unique_ptr<TerrainV2::Runtime> landscape;};
 RuntimeWorld& world;std::map<uint64_t,Record> records;
};
