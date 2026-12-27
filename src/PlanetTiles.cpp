#include "PlanetTiles.h"
#include "planet/PlanetGeography.h"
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
bool PlanetTiles::ReusePreview(PlanetTiles &previous) {
    if(m_physics || previous.m_physics || m_renderer || !previous.m_renderer || !m_tiles.empty())return false;
    auto base=surface.settings, prior=previous.surface.settings;
    base.geography.reset();
    prior.geography.reset();
    if(PlanetGeography::Painted(surface.settings)!=PlanetGeography::Painted(previous.surface.settings) ||
       base.palette!=prior.palette || base.paintTextures!=prior.paintTextures ||
       EncodePlanetSettings(base)!=EncodePlanetSettings(prior))return false;
    auto changes=PlanetGeography::Changes(previous.surface.settings,surface.settings);
    // A tile depends on its surface, central-difference normals and parent
    // interpolation. Use conservative caps including the rotated cube edges.
    auto centre=[](PlanetTileKey k) {
        double w=2./(1u<<k.level);
        return PlanetSurface::Direction(k.face,(k.x+.5)*w-1,(k.y+.5)*w-1);
    };
    std::vector<V> changed;
    for(auto k:changes)changed.push_back(centre(k));
    const double halo=changes.empty()?0:1.415/(1u<<changes.begin()->level);
    m_tiles.swap(previous.m_tiles);
    m_leaves.swap(previous.m_leaves);
    m_renderer=previous.m_renderer;
    m_meshOrigin=previous.m_meshOrigin;
    m_topology.swap(previous.m_topology);
    previous.m_renderer=nullptr;
    m_cutouts=std::move(previous.m_cutouts);
    m_fixedRims=std::move(previous.m_fixedRims);
    m_coverageDirty=previous.m_coverageDirty;
    for(auto &[k,t]:m_tiles) {
        auto mid=centre(k);
        const double reach=halo+(1.415+6./base.segments)/(1u<<k.level);
        if(std::none_of(changed.begin(),changed.end(),[&](auto d){return glm::distance(mid,d)<=reach;})) {
            ++m_retained;
            continue;
        }
        ++m_rebuilt;
        if(t.weights.IsValid()) {
            m_renderer->DestroyTexture(t.weights);
            t.weights={};
        }
        t.data=BuildPlanetTile(surface,k,base.segments);
        // Force an upload even if only the normals changed. Keep GPU handles.
        t.dependencies.clear();
        t.resolved.clear();
    }
    IndexLeaves();
    return true;
}
void PlanetTiles::ReleaseGraphics() {
    m_stats.viewSettled=false;
    if (!m_renderer) return;
    for (auto& [key, tile] : m_tiles) {
        m_renderer->DestroyMesh(tile.mesh);
        tile.mesh = {};
        if (tile.weights.IsValid()) m_renderer->DestroyTexture(tile.weights);
        tile.weights = {};
    }
    m_renderer = nullptr;
    m_topology.clear();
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
        m_stats.viewSettled = false;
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
    ++m_stats.builds;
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
// Matching a fine vertex to the line of a coarse triangle in doubles is
// insufficient. Subpixel rounding can put that vertex just off the line
// during rasterisation. Split exactly the coarse edges that have fine
// neighbours. Total new vertices are bounded by the fine leaf perimeters.
void PlanetTiles::StitchEdges() {
    if (m_topology == m_leaves) return;
    const unsigned n = surface.settings.segments;
    std::map<PlanetTileKey, std::vector<double>> cuts;
    for (const auto key : m_leaves) {
        const double width = 2. / (1u << key.level);
        for (int side = 0; side < 4; ++side) {
            // Probe across the open edge, including rotated cube neighbours.
            const bool vertical = (side & 1) != 0;
            const double fixed = (side == 1 || side == 2) ? 1. : 0.;
            auto ray = [&](double along, double out) {
                auto edge = fixed + (fixed ? out : -out);
                return PlanetSurface::Direction(key.face,
                    (key.x + (vertical ? edge : along))*width-1,
                    (key.y + (vertical ? along : edge))*width-1);
            };
            auto other = LeafAt(ray(.5, 1e-5));
            if (other.level >= key.level) continue;
            // Grid point on the coarser perimeter, in counter-clockwise
            // edge units starting at (0,0). Round in fine-grid units.
            const double ratio = 1u << (key.level - other.level);
            auto coord = [&](double t) {
                auto uv = PlanetSurface::FaceCoordinates(other.face, ray(t,0));
                return glm::round(((uv+1.)*(.5*(1u<<other.level)) -
                    glm::dvec2(other.x,other.y))*double(n)*ratio)/ratio;
            };
            auto a = coord(0), b = coord(1);
            auto &list = cuts[other];
            for (unsigned i=0;i<=n;++i) {
                auto p = a + (b-a)*(double(i)/n);
                double pos = p.y==0 ? p.x : p.x==n ? n+p.y :
                             p.y==n ? 3.*n-p.x : 4.*n-p.y;
                if (pos!=std::floor(pos)) list.push_back(pos);
            }
        }
    }
    for (auto key : m_leaves) {
        auto &t=m_tiles.at(key);
        auto it=cuts.find(key);
        if (it==cuts.end() && t.cuts.empty()) continue;
        auto next=it==cuts.end() ? std::vector<double>{} : std::move(it->second);
        std::sort(next.begin(),next.end());
        next.erase(std::unique(next.begin(),next.end()),next.end());
        if (next==t.cuts) continue;
        if (t.mesh.IsValid()) m_renderer->DestroyMesh(t.mesh);
        t.mesh={};
        t.cuts=std::move(next);
    }
    // An inactive parent needs its sampled surface for the reverse morph,
    // but keeping obsolete fans would charge every past neighbour layout.
    for (auto &[key,t]:m_tiles) if (!t.cuts.empty() && !m_leaves.count(key)) {
        if (t.mesh.IsValid()) m_renderer->DestroyMesh(t.mesh);
        t.mesh={};
        std::vector<double>().swap(t.cuts);
    }
    m_topology=m_leaves;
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
    bool changed = !tile.mesh.IsValid() || tile.resolved.empty();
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
    const bool local=settings.geography && settings.geography->HasPaint(key);
    image.width = image.height = nearby.empty() && !local ? 1 : 33;
    auto &level = image.levels.emplace_back();
    level.width = level.height = image.width;
    for (int y=0;y<image.height;++y)
        for (int x=0;x<image.width;++x) {
            const auto d = direction(x/32.,y/32.);
            glm::vec4 weights(1,0,0,0);
            for (const auto *stroke : nearby)
                weights = BlendPlanetPaint(weights,*stroke,settings.radius,d);
            if(local)weights=settings.geography->Paint(d,weights);
            for (unsigned i=0;i<4;++i)
                level.bytes.push_back(uint8_t(std::lround(weights[i]*255)));
        }
    return image;
}
}
void PlanetTiles::Upload(Tile& t) {
    // Preserve the surface and diagonal of PlanetTileData::Mesh. Morphing
    // only changes positions. A topology change replaces the index buffer.
    const unsigned n = surface.settings.segments, stride = n + 1;
    const bool painted = PlanetGeography::Painted(surface.settings);
    MeshData mesh;
    mesh.vertices.resize(t.resolved.size());
    for (unsigned i = 0; i < mesh.vertices.size(); ++i) {
        auto &v = mesh.vertices[i];
        v.position = glm::vec3(t.resolved[i] - m_meshOrigin);
        v.normal = glm::vec3(t.data.normals[i]);
        v.uv = {float(i % stride) / n, float(i / stride) / n};
        if (painted) v.uv1 = v.uv;
    }
    auto vertex = [&](unsigned edge) {
        switch ((edge/n)%4) {
          case 0: return edge%n;
          case 1: return (edge%n)*stride+n;
          case 2: return n*stride+n-edge%n;
          default: return (n-edge%n)*stride;
        }
    };
    mesh.vertices.reserve(t.resolved.size()+t.cuts.size());
    for (double pos : t.cuts) {
        const unsigned edge=unsigned(pos), a=vertex(edge), b=vertex(edge+1);
        auto &v=mesh.vertices.emplace_back();
        v.position=glm::vec3(glm::mix(t.resolved[a],t.resolved[b],pos-edge)-m_meshOrigin);
        v.normal=glm::mix(mesh.vertices[a].normal,mesh.vertices[b].normal,float(pos-edge));
        v.uv=glm::mix(mesh.vertices[a].uv,mesh.vertices[b].uv,float(pos-edge));
        if (painted) v.uv1=v.uv;
    }
    if (painted && !t.weights.IsValid())
        t.weights = m_renderer->CreateTexture(PaintPage(surface.settings, t.data.key));
    if (t.mesh.IsValid()) {
        if (!m_renderer->UpdateMeshVertices(t.mesh, mesh.vertices))
            throw std::runtime_error("planet morph vertex update failed");
        return;
    }
    mesh.indices.reserve(size_t(n)*n*6+t.cuts.size()*3);
    // A boundary triangle can have two split sides at a corner. Fan the
    // first side to the opposite vertex, then the second to the last cut.
    auto triangle=[&](unsigned a,unsigned b,unsigned c,unsigned ab,unsigned bc) {
        auto emit=[&](unsigned p,unsigned q,unsigned r) {
            mesh.indices.insert(mesh.indices.end(),{p,q,r});
        };
        auto cuts=[&](unsigned edge,unsigned start,unsigned opposite) {
            if(edge>=4*n) return start;
            for(auto it=std::lower_bound(t.cuts.begin(),t.cuts.end(),edge);
                it!=t.cuts.end() && *it<edge+1;++it) {
                const unsigned next=unsigned(t.resolved.size()+(it-t.cuts.begin()));
                emit(start,next,opposite);
                start=next;
            }
            return start;
        };
        const unsigned pivot=cuts(ab,a,c);
        emit(pivot,cuts(bc,b,pivot),c);
    };
    for (unsigned y = 0; y < n; ++y)
        for (unsigned x = 0; x < n; ++x) {
            const unsigned a = y * stride + x, b = a + 1, c = b + stride, d = a + stride;
            if (t.cuts.empty() || (x && y && x+1<n && y+1<n)) {
                mesh.indices.insert(mesh.indices.end(), {a,b,c,a,c,d});
            } else {
                triangle(a,b,c,y==0 ? x : 4*n,x+1==n ? n+y : 4*n);
                triangle(c,d,a,y+1==n ? 3*n-1-x : 4*n,x==0 ? 4*n-1-y : 4*n);
            }
        }
    t.mesh = m_renderer->CreateMesh(mesh);
}
void PlanetTiles::Prepare(Renderer& renderer,V eye,V origin,double fov,unsigned pixels,double dt){Prepare(renderer,std::vector<PlanetView>{{eye,fov,pixels}},origin,dt);}
void PlanetTiles::Prepare(Renderer& renderer,const std::vector<PlanetView>& views,V origin,double dt){const auto start=std::chrono::steady_clock::now();if(m_renderer&&m_renderer!=&renderer)throw std::logic_error("planet renderer owner changed");m_renderer=&renderer;
 m_stats.builds=0;
 auto selection=SelectPlanetTiles(surface,views,m_fixedRims,renderer.Quality().planetLodBias);
 // Shared samples must also round identically after upload and projection.
 // Anchor the active mesh set near the view, independent of physics rebases.
 const auto anchor = views.empty() ? origin : views.front().eye;
 if(m_tiles.empty() || glm::distance(m_meshOrigin,anchor)>2048.) {
     m_meshOrigin = glm::round(anchor/512.)*512.;
     for(auto &[_,tile]:m_tiles) {
         tile.dependencies.clear();
         tile.resolved.clear();
     }
 }
 m_stats.selectionMs=ms(start);const auto buildStart=std::chrono::steady_clock::now();std::set<PlanetTileKey> desired(selection.leaves.begin(),selection.leaves.end());if(m_tiles.empty()||m_coverageDirty){
  std::set<PlanetTileKey> keep=desired;for(auto k:desired)if(k.level)keep.insert(k.Parent());
  for(auto it=m_tiles.begin();it!=m_tiles.end();)if(!keep.count(it->first)){
   if(it->second.mesh.IsValid()) renderer.DestroyMesh(it->second.mesh);
   if(it->second.weights.IsValid()) renderer.DestroyTexture(it->second.weights);
   it=m_tiles.erase(it);
  }else ++it;
  m_leaves=desired;for(auto k:m_leaves)Ensure(k,1).morph=1;m_coverageDirty=false;
 }
 for(auto k:m_leaves)Ensure(k,1);
 // The selection partitions all six faces. Its strict ancestors are
 // precisely the cells that need subdivision. A missing key is at or
 // below a desired leaf. Index those ancestors once instead of scanning
 // the whole cover for every split and merge on every moving frame.
 std::set<PlanetTileKey> branches;
 for(auto k:desired) {
     while(k.level) {
         k=k.Parent();
         if(!branches.insert(k).second)break;
     }
 }
 unsigned groups=std::max(1u,surface.settings.buildsPerFrame/4);
 std::vector<std::pair<double,PlanetTileKey>> split;
 for(auto k:m_leaves) {
     if(!branches.count(k) || m_tiles.at(k).morph<1)continue;
     const auto centre=surface.TileCenter(k);
     double nearest=1e300;
     for(const auto &v:views)nearest=std::min(nearest,glm::length(centre-v.eye));
     split.emplace_back(nearest,k);
 }
 std::sort(split.begin(),split.end(),[](const auto &a,const auto &b){return a.first<b.first;});
 for(const auto &[distance,k]:split) {
     if(!groups || m_leaves.size()+3>surface.settings.maxTiles || m_tiles.size()+4>surface.settings.maxResident)break;
     const auto siblings=children(k);
     for(auto c:siblings)Ensure(c,0);
     m_leaves.erase(k);
     m_leaves.insert(siblings.begin(),siblings.end());
     --groups;
 }
 // Only entire sibling groups can merge. Keep all four children
 // stitched until they reach the coarse shape and the parent is ready.
 std::set<PlanetTileKey> parents;
 for(auto k:m_leaves)if(k.level)parents.insert(k.Parent());
 const double amount=surface.settings.morphSeconds>0?std::clamp(dt,0.,.1)/surface.settings.morphSeconds:1;
 std::set<PlanetTileKey> merging;
 std::vector<PlanetTileKey> ready;
 std::vector<std::pair<double,PlanetTileKey>> cold;
 double work=0;
 for(auto p:parents) {
     const auto siblings=children(p);
     if(branches.count(p) ||
        !std::all_of(siblings.begin(),siblings.end(),[&](auto c){return m_leaves.count(c);}))continue;
     double remaining=0;
     for(auto c:siblings) {
         merging.insert(c);
         remaining=std::max(remaining,m_tiles.at(c).morph);
     }
     if(remaining<=amount)ready.push_back(p);
     if(!m_tiles.count(p) && (amount>0 || remaining==0)) {
         // Spread cold sampling over the reverse morph. With five frames
         // left, sample a fifth of the remaining parents, then a quarter.
         work+=remaining<=amount ? 1. : 1./std::ceil(remaining/amount);
         cold.emplace_back(remaining,p);
     }
 }
 // Splits already consumed part of this frame's build allowance. Prepare
 // the most imminent replacements first. A late group can wait at zero.
 std::sort(cold.begin(),cold.end());
 for(const auto &[remaining,p]:cold) {
     if(work<=0 || m_stats.builds>=surface.settings.buildsPerFrame ||
        m_tiles.size()>=surface.settings.maxResident)break;
     Ensure(p,1);
     work-=1;
 }
 for(auto k:m_leaves) {
     auto& t=m_tiles.at(k);
     t.morph=std::clamp(t.morph+(merging.count(k)?-amount:amount),0.,1.);
 }
 for(auto p:ready) {
     auto it=m_tiles.find(p);
     if(it==m_tiles.end())continue;
     it->second.morph=1;
     for(auto c:children(p))m_leaves.erase(c);
     m_leaves.insert(p);
 }
 m_stats.buildMs=ms(buildStart);const auto uploadStart=std::chrono::steady_clock::now();IndexLeaves();
 StitchEdges();
 auto ordered=Leaves();std::sort(ordered.begin(),ordered.end(),[](auto a,auto b){return std::tie(a.level,a.face,a.x,a.y)<std::tie(b.level,b.face,b.x,b.y);});
 // A fast-travel destination can already have collision while the old
 // view is still merging and the destination is several levels too coarse.
 // This is a presentation observation only. Never gate physics on the GPU.
 bool settled=m_leaves==desired;
 for(auto k:ordered) {
     auto &tile=m_tiles.at(k);
     RefreshMesh(tile);
     if(tile.morph<1. || (!Masked(k) && !tile.mesh.IsValid()))settled=false;
 }
 m_stats.viewSettled=settled;

 // Retain only direct parents needed for reverse transitions. CPU/GPU products
 // have a hard bound even after an arbitrarily long trip around the planet.
 std::set<PlanetTileKey> keep=m_leaves;for(auto k:m_leaves)if(k.level)keep.insert(k.Parent());
 for(auto it=m_tiles.begin();it!=m_tiles.end();)if(!keep.count(it->first)){if(it->second.mesh.IsValid()) renderer.DestroyMesh(it->second.mesh);
   if(it->second.weights.IsValid()) renderer.DestroyTexture(it->second.weights);
   it=m_tiles.erase(it);}else ++it;
 m_stats.uploadMs=ms(uploadStart);m_stats.leaves=unsigned(m_leaves.size());m_stats.resident=unsigned(m_tiles.size());
 m_stats.stitchTriangles=0;
 unsigned drawn=0;
 for(auto k:m_leaves)if(!Masked(k)){
     ++drawn;
     m_stats.stitchTriangles+=unsigned(m_tiles.at(k).cuts.size());
 }
 m_stats.triangles=drawn*surface.settings.segments*surface.settings.segments*2 + m_stats.stitchTriangles;
 m_stats.maximumPixelError=selection.maximumPixelError;m_stats.budgetLimited=selection.budgetLimited;m_stats.prepareMs=ms(start);
}
void PlanetTiles::Draw(Renderer& renderer,V origin, const std::array<TextureHandle,4> &layers) const {
    for (auto k : m_leaves) {
        if (Masked(k)) continue;
        auto it=m_tiles.find(k);
        if (it==m_tiles.end() || !it->second.mesh.IsValid()) continue;
        const auto &tile=it->second;
        const glm::vec3 position(m_meshOrigin-origin);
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
