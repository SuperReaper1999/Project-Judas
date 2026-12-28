#pragma once
#include "PlanetTerrain.h"
#include "planet/PlanetCoverage.h"
#include "Renderer.h"
#include "PhysicsWorld.h"
#include <set>
#include <array>
#include <optional>
#include <chrono>
// Runtime residency is owned by the world (or the editor preview). No global
// cache, renderer-owned simulation state, or second terrain contact solver.
class PlanetTiles {
public:
 explicit PlanetTiles(PlanetSettings,PhysicsWorld* physics=nullptr,unsigned layer=0,CategoryMask mask=kAllCategories,CategoryMask tags=0);
 ~PlanetTiles();
 PlanetTiles(const PlanetTiles&)=delete;
 const PlanetSurface surface;
 struct Stats {unsigned leaves=6,resident=0,builds=0,triangles=0,stitchTriangles=0,colliders=0;double maximumPixelError=0,prepareMs=0,collisionMs=0,selectionMs=0,buildMs=0,uploadMs=0;bool budgetLimited=false,collisionReady=false,viewSettled=false;std::string error;};
 const Stats& State()const{return m_stats;}
 void Prepare(Renderer&,glm::dvec3 eye,glm::dvec3 origin,double fov,unsigned pixels,double dt);
 void Prepare(Renderer&,const std::vector<PlanetView>&,glm::dvec3 origin,double dt);
 void Draw(Renderer&,glm::dvec3 origin, const std::array<TextureHandle,4> &layers = {})const;
 // Explicit physical-interest set. Query readiness before creating/moving a
 // body into a new chart. Visual selection never removes physical support.
 bool Collision(glm::dvec3 absoluteFocus,glm::dvec3 origin,unsigned buildBudget=UINT32_MAX);
 bool Owns(BodyHandle h)const{for(const auto& entry:m_contacts)if(entry.second.body.id==h.id)return true;return false;}
 std::vector<BodyHandle> Bodies()const{std::vector<BodyHandle> out;for(const auto& [k,c]:m_contacts)if(!Masked(k))out.push_back(c.body);return out;}
 // Install only after replacement support is complete; removing an override
 // re-enables retained base support without cooking on the publication thread.
 bool SetTerrainPatch(uint64_t owner,std::optional<PlanetTerrainCutout>,bool active,std::string&);
 bool SetTerrainCutouts(const std::vector<PlanetTerrainCutout>&,std::string&);
 const std::vector<PlanetTerrainCutout>& TerrainCutouts()const{return m_cutouts;}
 void ClearCollision();
 // Editor-only immutable provider handoff, never swaps live physics.
 bool ReusePreview(PlanetTiles &previous);
 size_t RetainedPreviewTiles() const {return m_retained;}
 size_t RebuiltPreviewTiles() const {return m_rebuilt;}
 void ReleaseGraphics();
 void SetTags(CategoryMask);
 std::optional<glm::dvec3> CollisionFocus()const{return m_focus;}
 std::vector<PlanetTileKey> Leaves()const;
 // Borrow the prepared, edge-stitched mesh for a coincident editor
 // overlay. A handle is valid only until the next residency update.
 MeshHandle PreviewMesh(PlanetTileKey key, glm::dvec3 &anchor) const {
     anchor=m_meshOrigin;
     auto it=m_tiles.find(key);
     return it==m_tiles.end() || Masked(key) || !m_leaves.count(key) ? MeshHandle{} : it->second.mesh;
 }
 glm::dvec3 RenderPoint(PlanetTileKey,unsigned x,unsigned y)const;
private:
 struct Tile {PlanetTileData data;MeshHandle mesh;TextureHandle weights;double morph=1;uint64_t revision=0;std::vector<glm::dvec3> resolved;std::vector<double> cuts;std::vector<std::pair<PlanetTileKey,double>> dependencies;};
 struct Contact {BodyHandle body;glm::dvec3 anchor;};
 Renderer* m_renderer=nullptr;PhysicsWorld* m_physics=nullptr;
 unsigned m_layer;CategoryMask m_mask,m_tags;
 glm::dvec3 m_meshOrigin{};
 size_t m_retained=0,m_rebuilt=0;
 std::map<PlanetTileKey,Tile> m_tiles;
 std::set<PlanetTileKey> m_leaves;
 std::array<std::vector<std::pair<uint64_t,PlanetTileKey>>,6> m_ranges;
 void IndexLeaves();
 void StitchEdges();
 std::set<PlanetTileKey> m_topology;
 std::map<PlanetTileKey,Contact> m_contacts;
 std::map<PlanetTileKey,std::pair<glm::dvec3,std::shared_ptr<CollisionAsset>>> m_pendingCooks;
 Stats m_stats;
 std::optional<glm::dvec3> m_focus;
 std::vector<PlanetTerrainCutout> m_cutouts;
 std::map<uint64_t,std::pair<PlanetTerrainCutout,bool>> m_ownedCutouts;
 std::vector<PlanetTileKey> m_fixedRims;
 bool m_coverageDirty=false;
 bool Masked(PlanetTileKey)const;
 Tile& Ensure(PlanetTileKey,double morph);
 PlanetTileKey LeafAt(glm::dvec3 direction)const;
 void RefreshMesh(Tile&);
 void Upload(Tile&);
};
