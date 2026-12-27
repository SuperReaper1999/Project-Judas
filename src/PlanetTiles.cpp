#include "PlanetTiles.h"
#include "PlanetPaint.h"
#include "PlanetMaterial.h"
#include "TextureData.h"
#include "CollisionAsset.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <tuple>
#include <glm/gtc/quaternion.hpp>
namespace {
using V=glm::dvec3;
// Each collision tile is narrowed relative to a different float anchor.
// Extend only boundary samples along their outgoing grid edges to cover
// rounding cracks, including where face axes turn at cube corners.
void CoverCollisionRim(PlanetTileData &tile, unsigned n) {
    const auto original = tile.points;
    const unsigned stride = n + 1;
    for (unsigned y = 0; y <= n; ++y) {
        for (unsigned x = 0; x <= n; ++x) {
            if (x && x < n && y && y < n) continue;
            const unsigned i = y * stride + x;
            auto extend = [&](unsigned neighbour) {
                const V edge = original[i] - original[neighbour];
                const double length = glm::length(edge);
                if (length > 0)
                    tile.points[i] += edge * std::min(.0005 / length,
                        4.0 * n * std::numeric_limits<float>::epsilon());
            };
            if (!x || x == n) extend(x ? i - 1 : i + 1);
            if (!y || y == n) extend(y ? i - stride : i + stride);
        }
    }
}
uint64_t spread(uint64_t x){x=(x|(x<<16))&0x0000ffff0000ffffull;x=(x|(x<<8))&0x00ff00ff00ff00ffull;x=(x|(x<<4))&0x0f0f0f0f0f0f0f0full;x=(x|(x<<2))&0x3333333333333333ull;x=(x|(x<<1))&0x5555555555555555ull;return x;}
uint64_t morton(PlanetTileKey k){return (spread(k.x)|(spread(k.y)<<1))<<(2*(26-k.level));}
double ms(std::chrono::steady_clock::time_point start){return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();}
std::vector<PlanetTileKey> children(PlanetTileKey k){std::vector<PlanetTileKey> result;for(unsigned y=0;y<2;++y)for(unsigned x=0;x<2;++x)result.push_back({k.face,k.level+1,k.x*2+x,k.y*2+y});return result;}
V storedPoint(const PlanetTileData& data,const std::vector<V>& points,V direction,unsigned n){auto uv=PlanetSurface::FaceCoordinates(data.key.face,direction);const double count=double(1u<<data.key.level);const double sx=std::clamp(((uv.x+1)*.5*count-data.key.x)*n,0.,double(n)),sy=std::clamp(((uv.y+1)*.5*count-data.key.y)*n,0.,double(n));const unsigned x=std::min(unsigned(sx),n-1),y=std::min(unsigned(sy),n-1);const double u=sx-x,v=sy-y;const auto a=points[size_t(y)*(n+1)+x],c=points[size_t(y+1)*(n+1)+x+1];return v<=u?a*(1-u)+points[size_t(y)*(n+1)+x+1]*(u-v)+c*v:a*(1-v)+c*u+points[size_t(y+1)*(n+1)+x]*(v-u);}
bool descendant(PlanetTileKey k,PlanetTileKey p){return k.face==p.face&&k.level>=p.level&&(k.x>>(k.level-p.level))==p.x&&(k.y>>(k.level-p.level))==p.y;}
}
PlanetTiles::PlanetTiles(PlanetSettings settings,PhysicsWorld* physics,unsigned layer,CategoryMask mask,CategoryMask tags):surface(std::move(settings)),m_physics(physics),m_layer(layer),m_mask(mask),m_tags(tags){for(unsigned f=0;f<6;++f)m_leaves.insert({f,0,0,0});IndexLeaves();}
PlanetTiles::~PlanetTiles(){ClearCollision();ReleaseGraphics();}
void PlanetTiles::ReleaseGraphics() {
    if (!m_renderer) return;
    for (auto& [key, tile] : m_tiles) {
        m_renderer->DestroyMesh(tile.mesh);
        tile.mesh = {};
        if (tile.weights.IsValid()) m_renderer->DestroyTexture(tile.weights);
        tile.weights = {};
    }
    m_renderer = nullptr;
}
bool PlanetTiles::Masked(PlanetTileKey key) const {
    for (const auto &cut : m_cutouts)
        if (descendant(key, cut.tile))
            return true;
    return false;
}
bool PlanetTiles::SetTerrainCutouts(const std::vector<PlanetTerrainCutout> &cuts,
                                    std::string &error) {
    try {
        if (cuts == m_cutouts) {
            error.clear();
            return true;
        }
        std::vector<PlanetTileKey> pins;
        if(!PreparePlanetCoverage(surface,cuts,pins,error))return false;
        m_cutouts = cuts;
        m_fixedRims = std::move(pins);
        m_coverageDirty = true;
        if (m_physics)
            for (const auto &[key, contact] : m_contacts)
                m_physics->SetBodyEnabled(contact.body, !Masked(key));
        error.clear();
        return true;
    } catch (const std::exception &e) {
        error = e.what();
        return false;
    }
}
bool PlanetTiles::SetTerrainPatch(uint64_t owner,std::optional<PlanetTerrainCutout> cut,
                                  bool active,std::string &error) {
    if(!owner){error="planet terrain reservation requires an owner";return false;}
    auto next=m_ownedCutouts;
    if(cut)next[owner]={*cut,active};
    else if(!next.erase(owner)){error.clear();return true;}
    if(m_ownedCutouts.empty()&&!m_cutouts.empty()){
        error="manual planet coverage is already installed";return false;
    }
    std::vector<PlanetTerrainCutout> all,visible;
    for(const auto &[_,entry]:next){all.push_back(entry.first);if(entry.second)visible.push_back(entry.first);}
    std::vector<PlanetTileKey> pins;
    if(!PreparePlanetCoverage(surface,all,pins,error)||!SetTerrainCutouts(visible,error))return false;
    m_ownedCutouts=std::move(next);return true;
}
void PlanetTiles::SetTags(CategoryMask tags) {
    m_tags = tags;
    if (m_physics)
        for (const auto &[_, c] : m_contacts)
            m_physics->SetBodyTags(c.body, tags);
}
void PlanetTiles::ClearCollision() {
    if (m_physics)
        for (auto &[_, c] : m_contacts)
            m_physics->DestroyBody(c.body);
    m_contacts.clear();
    m_pendingCooks.clear();
    m_stats.colliders = 0;
    m_stats.collisionReady = false;
    m_focus.reset();
}
PlanetTiles::Tile &PlanetTiles::Ensure(PlanetTileKey key, double morph) {
    auto it = m_tiles.find(key);
    if (it != m_tiles.end())
        return it->second;
    Tile t;
    t.data = BuildPlanetTile(surface, key, surface.settings.segments);
    t.morph = morph;
    return m_tiles.emplace(key, std::move(t)).first->second;
}
std::vector<PlanetTileKey> PlanetTiles::Leaves() const {
    return {m_leaves.begin(), m_leaves.end()};
}
void PlanetTiles::IndexLeaves() {
    for (auto &range : m_ranges)
        range.clear();
    for (auto k : m_leaves)
        m_ranges[k.face].emplace_back(morton(k), k);
    for (auto &range : m_ranges)
        std::sort(range.begin(), range.end(),
                  [](const auto &a, const auto &b) { return a.first < b.first; });
}
PlanetTileKey PlanetTiles::LeafAt(V d) const {
    auto k = PlanetSurface::Locate(d, 26);
    auto code = morton(k);
    const auto &ranges = m_ranges[k.face];
    auto it = std::upper_bound(ranges.begin(), ranges.end(), code,
                               [](uint64_t a, const auto &b) { return a < b.first; });
    return std::prev(it)->second;
}
V PlanetTiles::RenderPoint(PlanetTileKey key, unsigned x, unsigned y) const {
    return m_tiles.at(key).resolved.at(size_t(y) * (surface.settings.segments + 1) + x);
}
void PlanetTiles::RefreshMesh(Tile &tile) {
    const auto key = tile.data.key;
    const auto n = surface.settings.segments;
    const double count = double(1u << key.level);
    const double epsilon = std::ldexp(1., -int(key.level)) * 1e-5;

    // On a dyadic cube face, an equal or coarser neighbour spans the
    // entire open edge. Finer neighbours follow this edge, never own it.
    // Resolve the four edges and four corners separately. Keep the same
    // canonical coarsest owner, tie order and minimum incident morph.
    struct Boundary { const Tile *owner; double alpha; };
    std::array<Boundary, 9> boundary{};
    std::set<PlanetTileKey> keys{key};
    for (unsigned y = 0; y < 3; ++y) {
        for (unsigned x = 0; x < 3; ++x) {
            if (x == 1 && y == 1) continue;
            const auto ray = PlanetSurface::Direction(key.face, 2 * (key.x + x * .5) / count - 1,
                                                      2 * (key.y + y * .5) / count - 1);
            const auto uv = PlanetSurface::FaceCoordinates(key.face, ray);
            auto &edge = boundary[3 * y + x];
            edge = {&tile, tile.morph};
            for (int dy = y == 0 ? -1 : 0; dy <= (y == 2 ? 1 : 0); ++dy) {
                for (int dx = x == 0 ? -1 : 0; dx <= (x == 2 ? 1 : 0); ++dx) {
                    const auto other = LeafAt(PlanetSurface::Direction(
                        key.face, uv.x + dx * epsilon, uv.y + dy * epsilon));
                    if (other.level > key.level || other == key) continue;
                    keys.insert(other);
                    const auto &neighbour = m_tiles.at(other);
                    const auto common = edge.owner->data.key;
                    if (other.level < common.level) {
                        edge = {&neighbour, neighbour.morph};
                    } else if (other.level == common.level) {
                        edge.alpha = std::min(edge.alpha, neighbour.morph);
                        if (other < common) edge.owner = &neighbour;
                    }
                }
            }
        }
    }

    std::vector<std::pair<PlanetTileKey, double>> dependencies;
    dependencies.reserve(keys.size());
    for (auto k : keys) {
        const auto &neighbour = m_tiles.at(k);
        dependencies.emplace_back(k, neighbour.morph);
        if (k.level < key.level)
            dependencies.emplace_back(k, double(neighbour.revision));
    }
    if (tile.mesh.IsValid() && dependencies == tile.dependencies) return;

    // Coarse tiles have already been resolved this frame. Interpolate
    // their actual triangles, including any morph along a cube seam.
    auto point = [&](unsigned x, unsigned y, size_t i) {
        if (x && y && x < n && y < n)
            return glm::mix(tile.data.parentPoints[i], tile.data.points[i], tile.morph);
        auto side = [n](unsigned v) { return v == 0 ? 0 : v == n ? 2 : 1; };
        const auto &edge = boundary[3 * side(y) + side(x)];
        const auto &shared = edge.owner->data;
        const auto direction = PlanetSurface::Direction(key.face,
            2 * (key.x + double(x) / n) / count - 1, 2 * (key.y + double(y) / n) / count - 1);
        if (shared.key.level < key.level)
            return storedPoint(shared, edge.owner->resolved, direction, n);
        auto p = storedPoint(shared, shared.points, direction, n);
        if (shared.key.level)
            p = glm::mix(storedPoint(shared, shared.parentPoints, direction, n), p, edge.alpha);
        return p;
    };
    bool changed = !tile.mesh.IsValid();
    tile.resolved.resize(tile.data.points.size());
    for (unsigned y = 0; y <= n; ++y) {
        for (unsigned x = 0; x <= n; ++x) {
            const size_t i = size_t(y) * (n + 1) + x;
            const auto p = point(x, y, i);
            if (!changed && tile.resolved[i] != p) changed = true;
            tile.resolved[i] = p;
        }
    }
    if (changed) {
        Upload(tile);
        ++tile.revision;
    }
    tile.dependencies = std::move(dependencies);
}
namespace {
// Immutable RGBA layer weights, sampled on cube coordinates independent of
// visual morph and origin. Distant untouched leaves need only one texel.
TextureData PaintPage(const PlanetSettings &settings, PlanetTileKey key) {
    const double count = double(1u<<key.level);
    auto direction = [&](double u, double v) {
        return PlanetSurface::Direction(key.face,2*(key.x+u)/count-1,2*(key.y+v)/count-1);
    };
    const auto centre = direction(.5,.5);
    std::vector<const PlanetPaintStroke *> nearby;
    for (const auto &stroke : settings.paint) {
        double reach = 0;
        for (auto d : stroke.path) reach = std::max(reach,glm::length(d-stroke.path.front()));
        if (glm::length(centre-stroke.path.front()) <= reach+stroke.width/settings.radius+2/count)
            nearby.push_back(&stroke);
    }
    TextureData image;
    image.width = image.height = nearby.empty() ? 1 : 33;
    auto &level = image.levels.emplace_back();
    level.width = level.height = image.width;
    for (int y=0;y<image.height;++y)
        for (int x=0;x<image.width;++x) {
            const auto d = direction(x/32.,y/32.);
            glm::vec4 weights(1,0,0,0);
            for (const auto *stroke : nearby)
                weights = BlendPlanetPaint(weights,*stroke,settings.radius,d);
            for (unsigned i=0;i<4;++i)
                level.bytes.push_back(uint8_t(std::lround(weights[i]*255)));
        }
    return image;
}
}
void PlanetTiles::Upload(Tile& t) {
    // The morph only changes vertex positions. Keep the same triangle
    // order and diagonal as PlanetTileData::Mesh, but share each sample
    // across its incident triangles and send the index buffer just once.
    const unsigned n = surface.settings.segments, stride = n + 1;
    const bool painted = !surface.settings.paint.empty();
    MeshData mesh;
    mesh.vertices.resize(t.resolved.size());
    for (unsigned i = 0; i < mesh.vertices.size(); ++i) {
        auto &v = mesh.vertices[i];
        v.position = glm::vec3(t.resolved[i] - t.data.origin);
        v.normal = glm::vec3(t.data.normals[i]);
        v.uv = {float(i % stride) / n, float(i / stride) / n};
        if (painted) v.uv1 = v.uv;
    }
    if (t.mesh.IsValid()) {
        if (!m_renderer->UpdateMeshVertices(t.mesh, mesh.vertices))
            throw std::runtime_error("planet morph vertex update failed");
        return;
    }
    mesh.indices.reserve(size_t(n) * n * 6);
    for (unsigned y = 0; y < n; ++y)
        for (unsigned x = 0; x < n; ++x) {
            const unsigned a = y * stride + x, b = a + 1, c = b + stride, d = a + stride;
            mesh.indices.insert(mesh.indices.end(), {a, b, c, a, c, d});
        }
    if (painted && !t.weights.IsValid())
        t.weights = m_renderer->CreateTexture(PaintPage(surface.settings, t.data.key));
    t.mesh = m_renderer->CreateMesh(mesh);
}
void PlanetTiles::Prepare(Renderer& renderer,V eye,V origin,double fov,unsigned pixels,double dt){Prepare(renderer,std::vector<PlanetView>{{eye,fov,pixels}},origin,dt);}
void PlanetTiles::Prepare(Renderer& renderer,const std::vector<PlanetView>& views,V origin,double dt){(void)origin;const auto start=std::chrono::steady_clock::now();if(m_renderer&&m_renderer!=&renderer)throw std::logic_error("planet renderer owner changed");m_renderer=&renderer;
 auto selection=SelectPlanetTiles(surface,views,m_fixedRims,renderer.Quality().planetLodBias);m_stats.selectionMs=ms(start);const auto buildStart=std::chrono::steady_clock::now();std::set<PlanetTileKey> desired(selection.leaves.begin(),selection.leaves.end());if(m_tiles.empty()||m_coverageDirty){
  std::set<PlanetTileKey> keep=desired;for(auto k:desired)if(k.level)keep.insert(k.Parent());
  for(auto it=m_tiles.begin();it!=m_tiles.end();)if(!keep.count(it->first)){
   if(it->second.mesh.IsValid()) renderer.DestroyMesh(it->second.mesh);
   if(it->second.weights.IsValid()) renderer.DestroyTexture(it->second.weights);
   it=m_tiles.erase(it);
  }else ++it;
  m_leaves=desired;for(auto k:m_leaves)Ensure(k,1).morph=1;m_coverageDirty=false;
 }
 for(auto k:m_leaves)Ensure(k,1);
 // Only complete sibling groups replace their parent. A frame can never show
 // an unprepared hole; the six coverage roots exist for the entire lifetime.
 unsigned groups=std::max(1u,surface.settings.buildsPerFrame/4);
 std::vector<PlanetTileKey> split;
 for(auto k:m_leaves){bool wants=false;for(auto d:desired)if(d.level>k.level&&descendant(d,k)){wants=true;break;}if(wants&&m_tiles.at(k).morph>=1)split.push_back(k);}
 std::sort(split.begin(),split.end(),[&](auto a,auto b){return ([&](){double x=1e300,y=1e300;for(const auto& v:views){x=std::min(x,glm::length(surface.TileCenter(a)-v.eye));y=std::min(y,glm::length(surface.TileCenter(b)-v.eye));}return x<y;})();});
 for(auto k:split){if(!groups||m_leaves.size()+3>surface.settings.maxTiles||m_tiles.size()+4>surface.settings.maxResident)break;for(auto c:children(k))Ensure(c,0);m_leaves.erase(k);for(auto c:children(k))m_leaves.insert(c);--groups;}
 // Reverse morph before coarsening. Siblings share their boundary alpha.
 std::set<PlanetTileKey> parents;for(auto k:m_leaves)if(k.level)parents.insert(k.Parent());
 std::set<PlanetTileKey> merging;
 for(auto p:parents){bool all=true,wants=false;for(auto c:children(p))all&=m_leaves.count(c)!=0;for(auto d:desired)if(descendant(p,d)){wants=true;break;}if(all&&wants)for(auto c:children(p))merging.insert(c);}
 const double amount=surface.settings.morphSeconds>0?std::clamp(dt,0.,.1)/surface.settings.morphSeconds:1;
 for(auto k:m_leaves){auto& t=m_tiles.at(k);t.morph=std::clamp(t.morph+(merging.count(k)?-amount:amount),0.,1.);}
 for(auto p:parents){bool done=true;for(auto c:children(p))done&=merging.count(c)&&m_tiles.at(c).morph==0;if(done){for(auto c:children(p))m_leaves.erase(c);m_leaves.insert(p);Ensure(p,1).morph=1;}}
 m_stats.buildMs=ms(buildStart);const auto uploadStart=std::chrono::steady_clock::now();IndexLeaves();
 auto ordered=Leaves();std::sort(ordered.begin(),ordered.end(),[](auto a,auto b){return std::tie(a.level,a.face,a.x,a.y)<std::tie(b.level,b.face,b.x,b.y);});
 for(auto k:ordered) RefreshMesh(m_tiles.at(k));

 // Retain only direct parents needed for reverse transitions. CPU/GPU products
 // have a hard bound even after an arbitrarily long trip around the planet.
 std::set<PlanetTileKey> keep=m_leaves;for(auto k:m_leaves)if(k.level)keep.insert(k.Parent());
 for(auto it=m_tiles.begin();it!=m_tiles.end();)if(!keep.count(it->first)){if(it->second.mesh.IsValid()) renderer.DestroyMesh(it->second.mesh);
   if(it->second.weights.IsValid()) renderer.DestroyTexture(it->second.weights);
   it=m_tiles.erase(it);}else ++it;
 m_stats.uploadMs=ms(uploadStart);m_stats.leaves=unsigned(m_leaves.size());m_stats.resident=unsigned(m_tiles.size());size_t drawn=m_leaves.size();if(!m_cutouts.empty())for(auto k:m_leaves)if(Masked(k))--drawn;m_stats.triangles=unsigned(drawn)*surface.settings.segments*surface.settings.segments*2;m_stats.maximumPixelError=selection.maximumPixelError;m_stats.budgetLimited=selection.budgetLimited;m_stats.prepareMs=ms(start);
}
void PlanetTiles::Draw(Renderer& renderer,V origin, const std::array<TextureHandle,4> &layers) const {
    for (auto k : m_leaves) {
        if (Masked(k)) continue;
        auto it=m_tiles.find(k);
        if (it==m_tiles.end() || !it->second.mesh.IsValid()) continue;
        const auto &tile=it->second;
        const glm::vec3 position(tile.data.origin-origin);
        if (!tile.weights.IsValid() || renderer.IsShadowPass()) {
            renderer.DrawMesh(tile.mesh,position,{1,0,0,0},glm::vec3(1),{},glm::vec3(.24f,.43f,.31f));
            continue;
        }
        // The terrain material interprets local Y as up for exposed slopes.
        const auto up=glm::normalize(tile.data.origin-surface.settings.center);
        const glm::dquat local(up,V(0,1,0));
        renderer.BeginTerrainMaterial(tile.weights,layers,surface.settings.palette,
            HasPlanetTextures(surface.settings) ? PlanetMaterialFrame(surface.settings,origin) :
                                                 glm::mat4(glm::mat4_cast(local)));
        renderer.DrawMesh(tile.mesh,position,{1,0,0,0},glm::vec3(1),{},glm::vec3(1));
        renderer.EndTerrainMaterial();
    }
}
bool PlanetTiles::Collision(V focus,V origin,unsigned buildBudget){auto start=std::chrono::steady_clock::now();m_stats.collisionReady=false;if(!m_physics){m_stats.error="no physics owner";return false;}
 try{if(!std::isfinite(glm::length(focus))||glm::length(focus-origin)>8192)throw std::runtime_error("planet collision focus outside local physics chart");auto model=glm::conjugate(glm::normalize(surface.settings.rotation))*glm::normalize(focus-surface.settings.center);const unsigned n=32;
 const auto level=PlanetCollisionLevel(surface.settings);
 auto central=PlanetSurface::Locate(model,level);const double tileWidth=2./std::ldexp(1.,int(level));auto uv=PlanetSurface::FaceCoordinates(central.face,model);
 // Neighbours are selected in cube coordinates, including outside a face.
 // Locate maps those rays back to their correct canonical adjacent face.
 int reach=int(std::ceil(surface.settings.collisionRadius/(surface.settings.radius*tileWidth*.33)))+1;
 const auto surfacePoint=surface.Sample(focus).point;
 if(reach>32)throw std::runtime_error("collision radius/spacing exceeds bounded neighbourhood");
 std::set<PlanetTileKey> wanted;
 for(int y=-reach;y<=reach;++y)for(int x=-reach;x<=reach;++x){auto d=PlanetSurface::Direction(central.face,uv.x+x*tileWidth*.5,uv.y+y*tileWidth*.5);auto k=PlanetSurface::Locate(d,level);if(glm::length(surface.TileCenter(k)-surfacePoint)<=surface.settings.collisionRadius+surface.TileRadius(k))wanted.insert(k);}
 if(wanted.size()>surface.settings.maxCollisionTiles)throw std::runtime_error("planet collision tile budget exceeded; reduce interest radius or author coarser collision spacing");
 // Prepare every missing immutable cook before retiring old support. Failed
 // preparation leaves all prior colliders intact, and reports unready.
 for(auto it=m_pendingCooks.begin();it!=m_pendingCooks.end();)if(!wanted.count(it->first))it=m_pendingCooks.erase(it);else ++it;
 bool preparing=false;for(auto k:wanted)if(!m_contacts.count(k)&&!m_pendingCooks.count(k)){if(!buildBudget){preparing=true;continue;}--buildBudget;auto tile=BuildPlanetTile(surface,k,n,false);CoverCollisionRim(tile,n);auto cook=std::make_shared<CollisionAsset>();std::string error;if(!CookCollision(tile.Mesh(1,0),{},*cook,error))throw std::runtime_error(error);m_pendingCooks.emplace(k,std::make_pair(tile.origin,cook));}
 if(preparing){m_stats.error.clear();m_stats.collisionMs=ms(start);return false;}
 std::vector<BodyHandle> installed;installed.reserve(m_pendingCooks.size());try{for(auto& [k,p]:m_pendingCooks){auto body=m_physics->CreateShape(Shape::Cooked(p.second,""),{glm::vec3(p.first-origin),{1,0,0,0}},false,0,.7f,0);installed.push_back(body);m_physics->SetCollisionFilter(body,m_layer,m_mask);m_physics->SetBodyTags(body,m_tags);m_physics->SetBodyEnabled(body,!Masked(k));m_contacts.emplace(k,Contact{body,p.first});}}catch(...){for(auto h:installed)m_physics->DestroyBody(h);for(auto& [k,_]:m_pendingCooks)m_contacts.erase(k);throw;}
 m_pendingCooks.clear();
 for(auto it=m_contacts.begin();it!=m_contacts.end();)if(!wanted.count(it->first)){m_physics->DestroyBody(it->second.body);it=m_contacts.erase(it);}else ++it;
 m_stats.error.clear();m_stats.collisionReady=true;m_focus=focus;
 }catch(const std::exception& e){m_stats.error=e.what();}
 m_stats.colliders=unsigned(m_contacts.size());m_stats.collisionMs=ms(start);return m_stats.collisionReady;
}
