#include "planet/PlanetGeography.h"
#include "planet/PlanetLattice.h"
#include "Scene.h"
#include "PlanetTiles.h"
#include "SceneFingerprint.h"
#include "terrain/TerrainPlanetChart.h"
#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <limits>
#include <sstream>
#include <tuple>

namespace {
using V = glm::dvec3;
using Node = PlanetFeature::Node;

// Bounds on working data, independent of site count and collision residency.
constexpr size_t SourceBytes = 16*1024*1024;
bool Fail(std::string &error, std::string message) { error=std::move(message); return false; }

using namespace PlanetLattice;
std::string Source(const PlanetFeature &p) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out<<std::setprecision(17)<<p.id<<' '<<p.frame.axis.x<<' '<<p.frame.axis.y<<' '<<p.frame.axis.z
       <<' '<<p.frame.altitude<<' '<<std::setprecision(9)<<p.local.x<<' '<<p.local.y<<' '<<p.local.z;
    if(p.ocean)out<<" ocean "<<p.halfExtents.y;
    else if(p.foundation)out<<" pad "<<std::setprecision(17)<<p.frame.bearing<<' '<<std::setprecision(9)
        <<p.halfExtents.x<<' '<<p.halfExtents.y<<' '<<p.halfExtents.z;
    else if(p.frame.arcRadius)out<<" arc "<<std::setprecision(17)<<p.frame.arcRadius<<' '<<p.mesh<<' '<<p.collider;
    else if(!p.mesh.empty())out<<" road "<<p.mesh<<' '<<p.collider;
    else {
        if(p.cell)out<<" basin "<<p.cell<<' ';
        else out<<" pond ";
        out<<p.bank<<' '<<p.halfExtents.x<<' '<<p.halfExtents.y<<' '<<p.halfExtents.z<<' '<<p.footprint.size();
        for(auto v:p.footprint)out<<' '<<v.x<<' '<<v.y;
    }
    out<<' '<<p.nodes.size();
    for(size_t i=0;i<p.nodes.size();) {
        size_t end=i+1;
        const auto &a=p.nodes[i];
        while(end<p.nodes.size() && p.nodes[end].face==a.face && p.nodes[end].y==a.y &&
              p.nodes[end].x==a.x+(end-i))++end;
        out<<' '<<a.face<<' '<<a.x<<' '<<a.y<<' '<<end-i<<' ';
        for(;i<end;++i) {
            uint32_t bits;
            static_assert(sizeof(bits)==sizeof(float));
            std::memcpy(&bits,&p.nodes[i].delta,sizeof(bits));
            for(int k=28;k>=0;k-=4)out.put("0123456789abcdef"[(bits>>k)&15]);
        }
    }
    return out.str();
}

bool Read(std::istream &in,PlanetFeature &p) {
    auto &d=p.frame.axis;
    std::string kind;
    if(!(in>>p.id>>d.x>>d.y>>d.z>>p.frame.altitude>>p.local.x>>p.local.y>>p.local.z>>kind))return false;
    if(kind=="ocean") {
        p.ocean=true;
        p.halfExtents=glm::vec3(1);
        if(!(in>>p.halfExtents.y))return false;
    }else if(kind=="pad"){
        p.foundation=true;
        if(!(in>>p.frame.bearing>>p.halfExtents.x>>p.halfExtents.y>>p.halfExtents.z))return false;
    }else if(kind=="road" || kind=="arc") {
        if(kind=="arc" && (!(in>>p.frame.arcRadius) || !(p.frame.arcRadius>0)))return false;
        if(!(in>>p.mesh>>p.collider) || p.mesh.size()!=32 || p.collider.size()!=32)return false;
    }else if(kind=="pond" || kind=="basin") {
        if(kind=="basin" && (!(in>>p.cell) || !(p.cell>0)))return false;
        unsigned count;
        if(!(in>>p.bank>>p.halfExtents.x>>p.halfExtents.y>>p.halfExtents.z>>count) || count<3 || count>16)return false;
        p.footprint.resize(count);
        for(auto &v:p.footprint)if(!(in>>v.x>>v.y))return false;
    }else return false;
    size_t remaining;
    if(!(in>>remaining) || remaining>WorkSamples)return false;
    while(remaining) {
        unsigned f,x,y,n;
        std::string data;
        if(!(in>>f>>x>>y>>n>>data) || !n || n>remaining || data.size()!=n*8)return false;
        for(unsigned i=0;i<n;++i) {
            uint32_t bits=0;
            for(unsigned k=0;k<8;++k) {
                char c=data[8*i+k];
                if(c>='0' && c<='9')bits=16*bits+(c-'0');
                else if(c>='a' && c<='f')bits=16*bits+(c-'a'+10);
                else return false;
            }
            Node node{f,x+i,y,0};
            std::memcpy(&node.delta,&bits,sizeof(bits));
            p.nodes.push_back(node);
        }
        remaining-=n;
    }
    return true;
}

bool IsValid(const PlanetFeature &p) {
    if(!(p.frame.arcRadius>=0 && std::isfinite(p.frame.arcRadius)) || !p.id || p.id>uint64_t(INT64_MAX) || !(std::abs(glm::length(p.frame.axis)-1)<1e-10) ||
       !std::isfinite(p.frame.altitude) || !std::isfinite(glm::length(p.local)) ||
       p.nodes.size()>WorkSamples)return false;
    if(p.ocean)return !p.cell && !p.foundation && !p.frame.arcRadius && !p.frame.bearing &&
        p.frame.axis==V(0,1,0) && p.mesh.empty() && p.collider.empty() && p.nodes.empty() &&
        p.local==glm::vec3(0) && p.footprint.empty() && p.halfExtents.x==1 && p.halfExtents.z==1 &&
        p.halfExtents.y>=.1f && p.halfExtents.y<=100000;
    if(p.cell && (p.foundation || !p.mesh.empty() || !(p.cell>=.05f && p.cell<=10 &&
       p.cell<=p.halfExtents.y && p.cell<=p.bank)))return false;
    if(p.foundation)return p.mesh.empty() && !p.frame.arcRadius && p.collider.empty() && p.footprint.empty() &&
        std::abs(p.frame.bearing)<=glm::pi<double>() && p.local==glm::vec3(0,p.halfExtents.y,0) &&
        glm::all(glm::greaterThan(p.halfExtents,glm::vec3(0))) && glm::all(glm::lessThanEqual(p.halfExtents,glm::vec3(64)));
    if(p.frame.bearing || (p.mesh.empty() && (p.frame.arcRadius || p.nodes.empty())))return false;
    if(!p.mesh.empty())
        return p.mesh.size()==32 && p.collider.size()==32 && p.footprint.empty() &&
               p.mesh.find_first_not_of("0123456789abcdef")==std::string::npos &&
               p.collider.find_first_not_of("0123456789abcdef")==std::string::npos;
    BasicWaterSettings water;
    water.halfExtents=p.halfExtents;
    water.footprint=p.footprint;
    std::string error;
    return p.collider.empty() && p.bank>=.125f && p.bank<=100 && p.footprint.size()>=3 && p.footprint.size()<=16 &&
           ValidateBasicWater(water,error);
}
} // namespace

glm::dmat3 PlanetFrame::Basis() const {
    auto x=glm::normalize(glm::cross(std::abs(axis.y)<.99 ? V(0,1,0) : V(0,0,-1),axis));
    const auto z=glm::cross(x,axis);
    return {x*cos(bearing)-z*sin(bearing),axis,z*cos(bearing)+x*sin(bearing)};
}
V PlanetFrame::Embed(V p) const {
    if(!arcRadius)return p;
    double r=std::hypot(p.x,p.z);
    if(!r)return p;
    double angle=r/arcRadius, scale=(arcRadius+p.y)*std::sin(angle)/r;
    // Avoid subtracting two nearly equal planet radii at the anchor.
    double half=std::sin(angle*.5);
    return {p.x*scale,p.y-2*(arcRadius+p.y)*half*half,p.z*scale};
}
V PlanetFrame::Coordinates(V p) const {
    if(!arcRadius)return p;
    double r=std::hypot(p.x,p.z), y=arcRadius+p.y;
    double f=r?arcRadius*std::atan2(r,y)/r:1.;
    return {p.x*f,std::hypot(r,y)-arcRadius,p.z*f};
}
glm::dmat3 PlanetFrame::Differential(V p) const {
    if(!arcRadius)return glm::dmat3(1);
    const double r=std::hypot(p.x,p.z),a=r/arcRadius,k=1+p.y/arcRadius;
    if(r<1.e-9)return {{k,0,0},{0,1,0},{0,0,k}};
    const V along(p.x/r,0,p.z/r),up(0,1,0),across(-along.z,0,along.x);
    return glm::outerProduct(k*(cos(a)*along-sin(a)*up),along) +
           glm::outerProduct(sin(a)*along+cos(a)*up,up) +
           glm::outerProduct(k*(sin(a)/a)*across,across);
}
glm::dmat3 PlanetFrame::Rotation(const PlanetSettings &s) const {
    return glm::mat3_cast(glm::normalize(s.rotation))*Basis();
}
V PlanetFrame::Origin(const PlanetSettings &s,V origin) const {
    return s.center-origin+glm::normalize(s.rotation)*(axis*(s.radius+altitude));
}

struct PlanetGeography::Page {
    std::array<float,Stride*Stride> heights{};
    std::bitset<Stride*Stride> filled;
};
const PlanetFeature *PlanetGeography::Find(const PlanetSettings &s,uint64_t id) {
    if(!s.geography || !id)return nullptr;
    const auto &entries=s.geography->m_features;
    auto i=entries.find(id);
    return i==entries.end()?nullptr:i->second.get();
}
const PlanetFeature *PlanetGeography::Find(const Scene &scene,uint64_t id,const SceneObject *&planet) {
    for(auto &o:scene.Objects())if(o.planet)
        if(auto *feature=Find(*o.planet,id)) { planet=&o;return feature; }
    planet=nullptr;
    return nullptr;
}
const PlanetFeature *PlanetGeography::Find(const Active &active,uint64_t id) {
    for(auto &[_,planet]:active)
        if(auto *f=Find(planet->surface.settings,id))return f;
    return nullptr;
}
bool PlanetGeography::ValidateOwners(const Scene &scene,std::string &error) {
    std::set<uint64_t> claimed;
    for(auto &root:scene.Objects())if(root.planet && root.planet->geography) {
        const auto &s=*root.planet;
        if(root.parent || root.prefabRoot)return Fail(error,"Geographic construction requires a scene planet.");
        for(auto &[id,p]:s.geography->m_features) {
            auto o=scene.Find(id);
            if(!o || o==&root || !claimed.insert(id).second || o->parent || o->prefabRoot || o->planet)
                return Fail(error,"A planet construction is missing or belongs to another object.");
            const auto rotation=p->frame.Rotation(s);
            const auto position=p->Position(s,scene.Settings().worldOrigin);
            const glm::quat q(glm::quat_cast(rotation));
            const auto &t=o->transform;
            if(t.scale!=glm::vec3(1) || glm::distance(position,t.position)>.0001f ||
               std::min(glm::length(q-t.rotation),glm::length(q+t.rotation))>1e-5f)
                return Fail(error,"Edit this feature in Draw road or Draw water. Its position and up follow the planet.");
            if(p->foundation) {
                if(!o->render || !o->body || o->body->motion!=SceneBodyMotion::Static ||
                   o->render->shape!=SceneShape::Box || o->body->shape!=SceneShape::Box ||
                   o->body->halfExtents!=p->halfExtents || o->render->halfExtents!=p->halfExtents)
                    return Fail(error,"Edit the anchored building base in Foundation. Keep its static box and collision together.");
            }else if(p->mesh.empty()) {
                if(p->ocean) {
                    if(!o->basicWater || o->fluidVolume || o->body || o->basicWater->waveAmplitude ||
                       o->basicWater->flow!=glm::vec3(0) || o->basicWater->halfExtents!=p->halfExtents ||
                       !o->basicWater->footprint.empty())
                        return Fail(error,"Edit the planet ocean level and depth in Draw water.");
                } else if(p->cell) {
                    if(!o->fluidVolume || o->body || o->basicWater)
                        return Fail(error,"Use Draw water to change the water mode.");
                    const auto &g=*o->fluidVolume;
                    const auto h=p->halfExtents;
                    if(g.spacing!=p->cell || g.fillHeight!=h.y ||
                       g.countX!=std::ceil(2*h.x/p->cell) || g.countZ!=std::ceil(2*h.z/p->cell) ||
                       g.countY!=std::ceil(h.y/p->cell)+1 || g.countX<2 || g.countZ<2 ||
                       g.seaEdge!=-1 || g.ConnectedTank() || g.fillOutline.size()!=p->footprint.size())
                        return Fail(error,"Use Draw water to resize the physical lake and its bed together.");
                    const auto half=glm::vec2(g.countX,g.countZ)*(.5f*g.spacing);
                    for(size_t i=0;i<p->footprint.size();++i)
                        if(g.fillOutline[i]!=p->footprint[i]+half)
                            return Fail(error,"The geographic water outline and grid seed disagree.");
                } else if(!o->basicWater || o->body || o->fluidVolume || o->basicWater->halfExtents!=p->halfExtents ||
                          o->basicWater->footprint!=p->footprint)
                    return Fail(error,"Use Draw water to reshape the pond and its bed together.");
            }else if(!o->render || o->render->meshAsset!=p->mesh || !o->body ||
                      o->body->collisionAsset!=p->collider ||
                      o->body->shape!=SceneShape::TriangleMesh || o->body->motion!=SceneBodyMotion::Static)
                return Fail(error,"Keep the graded road mesh and its static collision together.");
        }
    }
    return true;
}

bool PlanetGeography::Raster(const PlanetSettings &s,PlanetFeature &p,double reach,const Sample &sample,std::string &error){
    if(!(reach>0 && reach<s.radius*.5) || !(std::abs(glm::length(p.frame.axis)-1)<1e-10))
        return Fail(error,"Use a shorter local footprint on this planet.");
    const unsigned level=LevelFor(s), span=Side<<level;
    if(2*s.radius/span>.500001)
        return Fail(error,"The cube precision cannot represent a half-metre grade on this planet.");
    size_t visited=0;
    p.nodes.clear();
    auto visit=[&](auto &self,PlanetTileKey k)->bool {
        const double width=2./(1u<<k.level);
        const V middle=PlanetSurface::Direction(k.face,width*(k.x+.5)-1,width*(k.y+.5)-1);
        // Normalisation on the cube has operator norm <=1. Bound all
        // directions by half the diagonal before normalising.
        if(glm::length(middle-p.frame.axis)>reach/s.radius+width*.708)return true;
        if(k.level<level) {
            for(unsigned i=0;i<4;++i)
                if(!self(self,{k.face,k.level+1,k.x*2+(i&1u),k.y*2+(i>>1u)}))return false;
            return true;
        }
        if((visited+=Stride*Stride)>WorkSamples)
            return Fail(error,"This edit exceeds the local sample budget. Split it into smaller features.");
        for(unsigned j=0;j<=Side;++j)for(unsigned i=0;i<=Side;++i) {
            Node a{k.face,k.x*Side+i,k.y*Side+j,0};
            if((i==Side && a.x!=span) || (j==Side && a.y!=span))continue;
            auto d=Direction(a,span);
            if(glm::length(d-p.frame.axis)>reach/s.radius || PlanetSurface::Locate(d,0).face!=a.face)continue;
            if(sample(d,a.delta))p.nodes.push_back(a);
        }
        return true;
    };
    for(unsigned f=0;f<6;++f)if(!visit(visit,{f,0,0,0}))return false;
    std::sort(p.nodes.begin(),p.nodes.end(),Before);
    return !p.nodes.empty() || Fail(error,"No ground under the requested feature.");
}

bool PlanetGeography::Protected(const Node &n) const {
    bool conflict=false;
    Scatter(n,m_level,[&](auto k,int x,int y) {
        auto i=m_pages.find(k);
        if(i==m_pages.end())return;
        // No shared interpolation cell between independently movable
        // features, including a cell with an unchanged deck sample.
        for(int j=std::max(0,y-1);j<=std::min(int(Side),y+1);++j)
            for(int a=std::max(0,x-1);a<=std::min(int(Side),x+1);++a)
                conflict|=i->second->filled.test(a+j*Stride);
    });
    return conflict;
}

bool PlanetGeography::Update(const PlanetFeature *old,PlanetFeature *next,std::string &error) {
    // Only the staged index is writable. Affected pages are copied once.
    std::map<PlanetTileKey,std::shared_ptr<Page>> edits;
    auto edit=[&](PlanetTileKey k)->Page* {
        auto &slot=edits[k];
        if(!slot) {
            auto it=m_pages.find(k);
            if(it==m_pages.end() && (m_pages.size()+1)*sizeof(Page)>PageBytes)return nullptr;
            slot=it==m_pages.end()?std::make_shared<Page>():std::make_shared<Page>(*it->second);
            m_pages[k]=slot;
        }
        return slot.get();
    };
    if(old) {
        m_nodes-=old->nodes.size();
        m_bytes-=old->source.size()+66;
        for(const auto &n:old->nodes)Scatter(n,m_level,[&](auto k,unsigned x,unsigned y){
            auto page=edit(k);
            page->heights[x+y*Stride]=0;
            page->filled.reset(x+y*Stride);
        });
        m_features.erase(old->id);
    }
    if(next) {
        if(!IsValid(*next))return Fail(error,"Invalid geographic feature recipe.");
        const unsigned span=Side<<m_level;
        const Node *previous=nullptr;
        for(const auto &n:next->nodes) {
            if(n.face>=6 || n.x>span || n.y>span || !std::isfinite(n.delta) ||
               (previous && !Before(*previous,n)) ||
               PlanetSurface::Locate(Direction(n,span),0).face!=n.face)
                return Fail(error,"Invalid, repeated or noncanonical planet sample.");
            previous=&n;
            if(Protected(n))return Fail(error,"This would overlap another planet bed or road. Move the outline or narrow the bank or shoulder.");
        }
        bool full=false;
        for(const auto &n:next->nodes) {
            Scatter(n,m_level,[&](auto k,unsigned x,unsigned y){
                auto page=edit(k);
                if(!page){full=true;return;}
                page->heights[x+y*Stride]=n.delta;
                page->filled.set(x+y*Stride);
            });
            if(full)return Fail(error,"Planet page memory budget exceeded.");
        }
        next->source=Source(*next);
        next->revision=SceneFingerprintSha256(next->source);
        m_bytes+=next->source.size()+66;
        m_nodes+=next->nodes.size();
        if(m_bytes>SourceBytes || m_nodes*sizeof(Node)>PageBytes)
            return Fail(error,"Planet source budget exceeded. Nothing was applied.");
        const auto id=next->id;
        m_features.emplace(id,std::make_shared<const PlanetFeature>(std::move(*next)));
    }
    std::set<PlanetTileKey> keys;
    for(auto &[k,page]:edits) {
        if(page->filled.none()) {
            m_pages.erase(k);
            m_bounds.erase(k);
        }else {
            float peak=0;
            for(float h:page->heights)peak=std::max(peak,std::abs(h));
            m_bounds[k]=peak;
        }
        if(k.level)keys.insert(k.Parent());
    }
    while(!keys.empty()) {
        std::set<PlanetTileKey> parents;
        for(auto k:keys) {
            float peak=-1;
            for(unsigned i=0;i<4;++i) {
                auto it=m_bounds.find({k.face,k.level+1,2*k.x+(i&1u),2*k.y+(i>>1u)});
                if(it!=m_bounds.end())peak=std::max(peak,it->second);
            }
            if(peak<0)m_bounds.erase(k);
            else m_bounds[k]=peak;
            if(k.level)parents.insert(k.Parent());
        }
        keys.swap(parents);
    }
    return true;
}

namespace {
// An ocean is an equipotential surface, not an earthwork. Never silently
// feed a finite grid from it or place a second water volume in a lake.
bool SeaClearance(const PlanetSettings &s,const PlanetGeography::Entries &features,std::string &error) {
    const PlanetFeature *sea=nullptr;
    for(auto &[_,p]:features)if(p->ocean) {
        if(sea)return Fail(error,"This planet already has an ocean. Edit the existing water level.");
        sea=p.get();
        const double r=s.radius+p->frame.altitude;
        if(!(std::abs(p->frame.altitude)<s.radius/2 && r>p->halfExtents.y))
            return Fail(error,"Keep sea level within half a planet radius and the bottom above the centre.");
    }
    if(sea)for(auto &[_,p]:features)
        if(!p->ocean && p->mesh.empty() && !p->foundation &&
           p->frame.altitude+p->local.y-p->halfExtents.y<=sea->frame.altitude)
            return Fail(error,"The ocean would overlap an independent pond. Lower the sea or raise the pond bed.");
    return true;
}
}

bool PlanetGeography::Matches(const PlanetSettings &s) const {
    return m_base==TerrainV2::PlanetGeometryFingerprint(s);
}
bool PlanetGeography::Replace(PlanetSettings &s,PlanetFeature p,const std::string &expected,std::string &error) {
    auto old=Find(s,p.id);
    if(old?old->revision!=expected:!expected.empty())
        return Fail(error,"The ground feature changed. Reopen its current revision.");
    auto draft=std::make_shared<PlanetGeography>();
    if(s.geography)*draft=*s.geography;
    else {
        draft->m_level=LevelFor(s);
        draft->m_base=TerrainV2::PlanetGeometryFingerprint(s);
    }
    if(p.frame.arcRadius && p.frame.arcRadius!=s.radius+p.frame.altitude)
        return Fail(error,"The road projection does not match its ground radius.");
    if(!draft->Update(old,&p,error) || !SeaClearance(s,draft->m_features,error))return false;
    auto next=s;
    next.geography=draft;
    if(!ValidatePlanetSettings(next,error))return false;
    s=std::move(next);
    return true;
}
bool PlanetGeography::Remove(PlanetSettings &s,uint64_t id,std::string &error) {
    auto old=Find(s,id);
    if(!old)return Fail(error,"The geographic feature has already been removed.");
    auto draft=std::make_shared<PlanetGeography>(*s.geography);
    if(!draft->Update(old,nullptr,error))return false;
    s.geography=draft->m_features.empty() && !draft->HasGround()?nullptr:draft;
    return true;
}
std::string PlanetGeography::Encode() const {
    std::string text=m_base;
    text.reserve(EncodedSize());
    AppendGround(text);
    for(const auto &[_,p]:m_features)text+=' '+p->revision+' '+p->source;
    return text;
}
bool PlanetGeography::Decode(PlanetSettings &s,const std::string &text,std::string &error) {
    auto draft=std::make_shared<PlanetGeography>();
    draft->m_level=LevelFor(s);
    std::istringstream in(text);
    in.imbue(std::locale::classic());
    if(!(in>>draft->m_base) || !draft->Matches(s))return Fail(error,"The geographic source changed.");
    in>>std::ws;
    if(in.peek()=='G' && !draft->LoadGround(in,error))return false;
    uint64_t last=0;
    while(in>>std::ws && !in.eof()) {
        PlanetFeature p;
        std::string hash;
        if(!(in>>hash) || hash.size()!=64 || !Read(in,p) || p.id<=last)
            return Fail(error,"Invalid planetary feature source or duplicate owner.");
        last=p.id;
        if(p.frame.arcRadius && p.frame.arcRadius!=s.radius+p.frame.altitude)return Fail(error,"Road arc radius changed.");
        if(!draft->Update(nullptr,&p,error))return false;
        if(draft->m_features.at(last)->revision!=hash)return Fail(error,"Damaged planetary feature revision.");
    }
    if((!last && !draft->HasGround()) || !in.eof())return Fail(error,"Incomplete geographic index.");
    if(!SeaClearance(s,draft->m_features,error))return false;
    s.geography=std::move(draft);
    return true;
}
double PlanetGeography::Maximum() const {
    double result=0;
    for(unsigned f=0;f<6;++f)result=std::max(result,Bound({f,0,0,0}));
    return result;
}
double PlanetGeography::Bound(PlanetTileKey k) const {
    while(k.level>m_level)k=k.Parent();
    auto it=m_bounds.find(k);
    auto a=Area(k);
    return (it==m_bounds.end()?0.:it->second)+(a?a->peak:0.);
}
bool PlanetGeography::Intersects(PlanetTileKey k) const {
    while(k.level>m_level)k=k.Parent();
    return m_bounds.count(k);
}
double PlanetGeography::Delta(V d) const {
    const double h0=Soil(d);
    if(m_pages.empty())return h0;
    const auto k=PlanetSurface::Locate(d,m_level);
    auto page=m_pages.find(k);
    if(page==m_pages.end())return h0;
    auto uv=(PlanetSurface::FaceCoordinates(k.face,d)+1.)*(.5*(1u<<m_level));
    auto xy=glm::clamp((uv-glm::dvec2(k.x,k.y))*double(Side),glm::dvec2(0),glm::dvec2(Side));
    const unsigned x=std::min(Side-1,unsigned(xy.x)),y=std::min(Side-1,unsigned(xy.y));
    auto h=[&](unsigned i,unsigned j){return double(page->second->heights[j*Stride+i]);};
    return h0+glm::mix(glm::mix(h(x,y),h(x+1,y),xy.x-x),glm::mix(h(x,y+1),h(x+1,y+1),xy.x-x),xy.y-y);
}
std::set<PlanetTileKey> PlanetGeography::Changes(const PlanetSettings &a,const PlanetSettings &b) {
    std::set<PlanetTileKey> result;
    for(auto &p:{a.geography,b.geography})if(p) {
        auto &other=p==a.geography?b.geography:a.geography;
        for(auto &[key,page]:p->m_ground){
            if(other) {
                auto it=other->m_ground.find(key);
                if(it!=other->m_ground.end() && it->second==page)continue;
            }
            result.insert(key);
        }
        for(auto &[key,page]:p->m_pages){
            if(other) {
                auto it=other->m_pages.find(key);
                if(it!=other->m_pages.end() && it->second==page)continue;
            }
            result.insert(key);
        }
    }
    return result;
}
