#include "planet/PlanetLattice.h"
#include "PlanetPaint.h"
#include "SceneFingerprint.h"
#include "terrain/TerrainPlanetChart.h"
#include <algorithm>
#include <cstring>
#include <sstream>

namespace {
using namespace PlanetLattice;
using Key=PlanetTileKey;
constexpr size_t MaxProducts=16*1024*1024;
bool Fail(std::string &err,const char *msg){err=msg;return false;}

// Store only authored samples, once. Scatter rebuilds the shared edge cache.
// Float bits keep a cold continuation identical without decimal drift.
void Put(std::string &out,unsigned x,unsigned digits) {
    while(digits)out.push_back("0123456789abcdef"[(x>>(4*--digits))&15]);
}
void Scalar(std::string &out,float x) {
    uint32_t bits;
    std::memcpy(&bits,&x,4);
    Put(out,bits,8);
}
bool Take(std::istream &in,unsigned &x,unsigned digits) {
    x=0;
    while(digits--) {
        int c=in.get();
        if(c>='0' && c<='9')x=16*x+c-'0';
        else if(c>='a' && c<='f')x=16*x+c-'a'+10;
        else return false;
    }
    return true;
}
bool Scalar(std::istream &in,float &x) {
    unsigned bits=0;
    if(!Take(in,bits,8))return false;
    std::memcpy(&x,&bits,4);
    return std::isfinite(x);
}
bool Canonical(Key k,unsigned i) {
    auto x=i%Stride,y=i/Stride;
    unsigned count=1u<<k.level;
    if((x==Side && k.x+1<count) || (y==Side && k.y+1<count))return false;
    if((x || k.x) && x<Side && (y || k.y) && y<Side)return true;
    return PlanetSurface::Locate(Direction({k.face,Side*k.x+x,Side*k.y+y,0},Side*count),0).face==k.face;
}

struct Location {
    Key key;
    unsigned index;
    double fx,fy;
    Location(V d,unsigned level) {
        key=PlanetSurface::Locate(d,level);
        auto uv=(PlanetSurface::FaceCoordinates(key.face,d)+1.)*(.5*(1u<<level));
        auto xy=glm::clamp((uv-glm::dvec2(key.x,key.y))*double(Side),glm::dvec2(0),glm::dvec2(Side));
        unsigned x=std::min(Side-1,unsigned(xy.x)),y=std::min(Side-1,unsigned(xy.y));
        index=y*Stride+x;
        fx=xy.x-x;
        fy=xy.y-y;
    }
    template<class T,class F> T Mix(F get) const {
        return glm::mix(glm::mix(T(get(index)),T(get(index+1)),fx),
                        glm::mix(T(get(index+Stride)),T(get(index+Stride+1)),fx),fy);
    }
};
} // namespace

struct PlanetGeography::Ground {
    std::array<float,Stride*Stride> height{};
    // Premultiplied layer weights. The remaining coverage belongs to the
    // original paint provider so old textured planets remain editable.
    std::array<glm::vec4,Stride*Stride> ink;
    std::string record;
    Ground(){ink.fill(glm::vec4(0));}
    Region Seal(Key key) {
        std::string heights,body;
        Region summary;
        for(unsigned i=0;i<height.size();++i) {
            float h=height[i];
            bool painted=ink[i]!=glm::vec4(0);
            if(!h && !painted)continue;
            summary.painted|=painted;
            if(h) {
                summary.peak=std::max(summary.peak,std::abs(h));
                Put(heights,i,3);
                Scalar(heights,h);
            }
            if(!Canonical(key,i))continue;
            Put(body,i,3);
            Put(body,(h?1:0)+(painted?2:0),1);
            if(h)Scalar(body,h);
            if(painted)for(int j=0;j<4;++j)Scalar(body,ink[i][j]);
        }
        // Include mirrored heights here. A chart on the other side of a
        // seam must rebind even when this page owns no canonical samples.
        if(!heights.empty())summary.heightRevision=SceneFingerprintSha256(heights);
        record.clear();
        if(!body.empty()){
            Put(record,key.face,1);
            Put(record,key.x,7);
            Put(record,key.y,7);
            Put(record,unsigned(body.size()),4);
            record+=body;
        }
        return summary;
    }
};

const PlanetGeography::Region *PlanetGeography::Area(Key key) const {
    if(m_ground.empty())return nullptr;
    while(key.level>m_level)key=key.Parent();
    auto it=m_regions.find(key);
    return it==m_regions.end()?nullptr:&it->second;
}
std::string PlanetGeography::GroundRevision(Key key) const {
    auto r=Area(key);
    return r?r->heightRevision:"";
}
bool PlanetGeography::HasPaint(Key key) const {
    auto r=Area(key);
    return r && r->painted;
}
double PlanetGeography::Soil(V d) const {
    if(m_ground.empty())return 0;
    Location uv(d,m_level);
    auto p=m_ground.find(uv.key);
    if(p==m_ground.end())return 0;
    return uv.Mix<double>([&](unsigned i){return p->second->height[i];});
}
glm::vec4 PlanetGeography::Paint(V d,glm::vec4 base) const {
    if(!m_painted)return base;
    Location uv(d,m_level);
    auto p=m_ground.find(uv.key);
    if(p==m_ground.end())return base;
    const glm::vec4 layer(uv.Mix<glm::dvec4>([&](unsigned i){return p->second->ink[i];}));
    return layer+base*std::max(0.f,1.f-glm::dot(layer,glm::vec4(1)));
}
PlanetSettings PlanetGeography::GroundOnly(PlanetSettings s) {
    if(!s.geography || s.geography->m_features.empty())return s;
    if(!s.geography->HasGround())s.geography.reset();
    else {
        auto raw=std::make_shared<PlanetGeography>(*s.geography);
        raw->m_features.clear();
        raw->m_pages.clear();
        raw->m_bounds.clear();
        raw->m_bytes=raw->m_nodes=0;
        s.geography=std::move(raw);
    }
    return s;
}

bool PlanetGeography::ProjectedBed(PlanetSettings &s,const PlanetHeightPatch *patch,std::string &error) {
    if(HasFeatures(s) || (s.geography && !s.geography->Matches(s)) || (!patch && s.patches.empty()))
        return Fail(error,"An independent feature or a changed ground source blocks this projected bed.");
    auto next=s;
    if(patch)next.patches.push_back(*patch);
    else next.patches.pop_back();
    if(s.geography) {
        auto revised=std::make_shared<PlanetGeography>(*s.geography);
        revised->m_base=TerrainV2::PlanetGeometryFingerprint(next);
        next.geography=revised;
    }
    if(!ValidatePlanetSettings(next,error))return false;
    s=std::move(next);
    return true;
}

bool PlanetGeography::Publish(Edits &edits,std::string &error) {
    std::set<Key> parents;
    for(auto &[key,page]:edits) {
        auto old=m_ground.find(key);
        if(old!=m_ground.end())m_groundBytes-=old->second->record.size();
        auto r=page->Seal(key);
        if(!r.painted && !r.peak) {
            m_ground.erase(key);
            m_regions.erase(key);
        }else{
            m_ground[key]=page;
            m_regions[key]=std::move(r);
            m_groundBytes+=page->record.size();
        }
        if(key.level)parents.insert(key.Parent());
    }
    if(m_ground.size()*sizeof(Ground)>PageBytes)
        return Fail(error,"This surface would exceed the resident ground source budget.");
    while(!parents.empty()) {
        std::set<Key> next;
        for(auto k:parents) {
            Region r;
            std::string digest;
            for(unsigned i=0;i<4;++i) {
                auto p=m_regions.find({k.face,k.level+1,2*k.x+(i&1u),2*k.y+i/2});
                if(p==m_regions.end())continue;
                r.painted|=p->second.painted;
                r.peak=std::max(r.peak,p->second.peak);
                if(p->second.peak)digest+=char('0'+i)+p->second.heightRevision;
            }
            if(r.peak)r.heightRevision=SceneFingerprintSha256(digest);
            if(!r.painted && !r.peak)m_regions.erase(k);
            else m_regions[k]=std::move(r);
            if(k.level)next.insert(k.Parent());
        }
        parents.swap(next);
    }
    m_painted=false;
    for(unsigned f=0;f<6;++f)m_painted|=HasPaint({f,0,0,0});
    return true;
}
void PlanetGeography::AppendGround(std::string &out) const {
    if(m_ground.empty())return;
    std::string records;
    records.reserve(m_groundBytes);
    for(auto &[_,p]:m_ground)records+=p->record;
    out+=" G "+SceneFingerprintSha256(records)+" "+records;
}
bool PlanetGeography::LoadGround(std::istream &in,std::string &error) {
    char marker;
    std::string hash,data;
    auto bad=[&](){return Fail(error,"Invalid, noncanonical or damaged planet surface pages.");};
    if(!(in>>marker>>hash>>data) || marker!='G' || hash!=SceneFingerprintSha256(data))return bad();
    std::istringstream records(data);
    Edits edits;
    while(records.peek()!=EOF) {
        Key k{0,m_level,0,0};
        unsigned len;
        if(!Take(records,k.face,1) || k.face>=6 || !Take(records,k.x,7) || !Take(records,k.y,7) ||
           k.x>=(1u<<m_level) || k.y>=(1u<<m_level) || !Take(records,len,4) ||
           !len || len>44*Stride*Stride)return bad();
        while(len) {
            unsigned idx,flags;
            if(!Take(records,idx,3) || idx>=Stride*Stride || !Take(records,flags,1) ||
               !flags || flags>3 || !Canonical(k,idx))return bad();
            unsigned bytes=4+8*(flags&1u)+16*(flags&2u);
            if(len<bytes)return bad();
            len-=bytes;
            Node node{k.face,Side*k.x+idx%Stride,Side*k.y+idx/Stride,0};
            if((flags&1u) && (!Scalar(records,node.delta) || !node.delta))return bad();
            glm::vec4 ink(0);
            if(flags&2u) {
                for(int i=0;i<4;++i)
                    if(!Scalar(records,ink[i]) || ink[i]<0 || ink[i]>1)return bad();
                if(ink==glm::vec4(0) || glm::dot(ink,glm::vec4(1))>1.000001f)return bad();
            }
            Scatter(node,m_level,[&](Key at,unsigned x,unsigned y){
                auto &p=edits[at];
                if(!p)p=std::make_shared<Ground>();
                p->height[y*Stride+x]=node.delta;
                p->ink[y*Stride+x]=ink;
            });
            if(edits.size()*sizeof(Ground)>PageBytes)return bad();
        }
    }
    if(!Publish(edits,error))return false;
    std::string verify;
    AppendGround(verify);
    return verify==" G "+hash+" "+data || bad();
}

bool PlanetGeography::Edit(PlanetSettings &s,const PlanetPaintStroke &stroke,
                           Brush brush,double metres,std::string &error) {
    const auto &path=stroke.path;
    const double width=stroke.width;
    if(path.empty() || path.size()>4096 || stroke.layer>3 || !std::isfinite(metres) ||
       !(width>=std::max(.5,2*s.collisionSpacing) && width<s.radius))
        return Fail(error,"Use a footprint at least two collision samples wide and a shorter continuous stroke.");
    for(auto d:path)if(!(std::abs(glm::length(d)-1)<1e-6 && glm::dot(d,path.front())>.5))
        return Fail(error,"Keep this stroke inside a local hemisphere.");
    const auto level=LevelFor(s);
    if(2*s.radius/(Side<<level)>.500001)return Fail(error,"Insufficient planet precision for this brush.");
    // One gesture samples one frozen surface. Retracing the same ground
    // within the stroke never doubles a height or darkens the layer twice.
    const PlanetSurface before(s);
    const double target=before.HeightAt(path.front());
    auto copy=std::make_shared<PlanetGeography>();
    if(s.geography)*copy=*s.geography;
    else {
        copy->m_base=TerrainV2::PlanetGeometryFingerprint(s);
        copy->m_level=level;
    }
    Edits changes;
    size_t visited=0,products=0;
    auto limit=[&](){return Fail(error,"This stroke exceeds the local sampling budget. Split it into shorter passes.");};
    auto visit=[&](auto &self,Key k)->bool {
        const double w=2./(1u<<k.level);
        if((products+=path.size())>MaxProducts)return limit();
        const V middle=PlanetSurface::Direction(k.face,w*(k.x+.5)-1,w*(k.y+.5)-1);
        // Reject entire branches whose angular cap misses the swept brush.
        if(!PlanetBrushWeight(path,s.radius,width+s.radius*.708*w,middle))return true;
        if(k.level<level) {
            for(unsigned i=0;i<4;++i)
                if(!self(self,{k.face,k.level+1,k.x*2+(i&1u),k.y*2+i/2}))return false;
            return true;
        }
        if((visited+=Stride*Stride)>WorkSamples || (products+=path.size()*Stride*Stride)>MaxProducts)
            return limit();
        auto orig=copy->m_ground.find(k);
        for(unsigned i=0;i<Stride*Stride;++i) {
            if(!Canonical(k,i))continue;
            Node node{k.face,k.x*Side+i%Stride,k.y*Side+i/Stride,0};
            auto d=Direction(node,Side<<level);
            double strength=PlanetBrushWeight(path,s.radius,width,d);
            if(strength<=0)continue;
            float height=orig==copy->m_ground.end()?0:orig->second->height[i];
            auto ink=orig==copy->m_ground.end()?glm::vec4(0):orig->second->ink[i];
            if(brush==Brush::Paint) {
                glm::vec4 colour(0);
                colour[stroke.layer]=1;
                auto v=glm::mix(ink,colour,float(strength));
                if(v==ink)continue;
                ink=v;
            }else{
                if(copy->Protected(node))
                    return Fail(error,"This stroke touches an authored bed or grade. Move the brush clear or edit that feature.");
                double delta=metres;
                if(brush==Brush::Smooth) {
                    // An eight-point tangent ring samples across neighbouring
                    // pages and rotated faces using the same radial provider.
                    const auto basis=PlanetFrame{d,0}.Basis();
                    double sum=0;
                    for(unsigned a=0;a<8;++a) {
                        const double t=glm::pi<double>()*a/4;
                        sum+=before.HeightAt(d*s.radius+(basis[0]*std::cos(t)+basis[2]*std::sin(t))*(.5*width));
                    }
                    delta=.5*(sum/8-before.HeightAt(d));
                }else if(brush==Brush::Flatten)delta=target-before.HeightAt(d);
                float h=float(height+delta*strength);
                if(height==h)continue;
                height=h;
            }
            Scatter(node,level,[&](Key at,unsigned x,unsigned y){
                auto &p=changes[at];
                if(!p) {
                    auto old=copy->m_ground.find(at);
                    p=old==copy->m_ground.end()?std::make_shared<Ground>():
                                                std::make_shared<Ground>(*old->second);
                }
                p->height[y*Stride+x]=height;
                p->ink[y*Stride+x]=ink;
            });
        }
        return true;
    };
    for(unsigned f=0;f<6;++f)if(!visit(visit,{f,0,0,0}))return false;
    if(changes.empty())return Fail(error,"Nothing changed in this footprint.");
    if(!copy->Publish(changes,error))return false;
    auto next=s;
    next.geography=copy->HasGround() || !copy->m_features.empty()?copy:nullptr;
    if(!ValidatePlanetSettings(next,error))return false;
    s=std::move(next);
    return true;
}
