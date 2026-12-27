#include "TerrainPlanetVolume.h"
#include "planet/PlanetGeography.h"
#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace TerrainV2::PlanetVolume {
namespace {
using V=glm::dvec3;
using Key=PlanetTileKey;
constexpr unsigned cells=64; // Two physical leaves per side, common vertical sampling.
constexpr unsigned maxCopies=64; // Coverage reservation budget, also checked in aggregate.
float Pitch(double radius,unsigned level) {
    return float(std::ldexp(2*radius,-int(level))/cells);
}
bool Same(const Edit &a,const Edit &b) {
    return a.sequence==b.sequence && a.kind==b.kind && a.radius==b.radius && a.model==b.model;
}
void Require(bool ok,const char *why) {
    if(!ok)throw std::invalid_argument(why);
}
glm::vec3 Local(Key k,double radius,V m) {
    const auto p=PlanetSurface::FaceCoordinates(k.face,m);
    const double n=double(1u<<k.level),span=Pitch(radius,k.level)*double(cells);
    return glm::vec3(((p.x+1)*n*.5-k.x-.5)*span,glm::length(m)-radius,
                     (k.y+.5-(p.y+1)*n*.5)*span);
}
// A tile is a cone whose cross-section is a rectangle on a cube face.
// The closest point on the unit sphere is inside that rectangle or on
// one of its four great-circle arcs. Test distance to its ray in metres,
// avoiding subtraction of nearly equal squared planet radii.
bool Touches(Key k,V p,double width) {
    const double n=double(1u<<k.level);
    const double x=2*k.x/n-1,y=2*k.y/n-1,h=2/n;
    const auto a=PlanetSurface::Direction(k.face,0,0);
    const double w=glm::dot(a,p);
    if(w>0) {
        const auto uv=PlanetSurface::FaceCoordinates(k.face,p);
        if(uv.x>=x && uv.x<=x+h && uv.y>=y && uv.y<=y+h)return true;
    }
    auto direction=[&](double u,double v){return PlanetSurface::Direction(k.face,u,v);};
    auto arc=[&](V start,V end) {
        V tangent=end-start*glm::dot(start,end);
        // The closest ray is either end or the projection onto this arc.
        auto near=[&](V d){return glm::length(p-d*std::max(0.,glm::dot(p,d)))<=width;};
        if(glm::dot(tangent,p)<=0)return near(start);
        if(glm::dot(start-end*glm::dot(end,start),p)<=0)return near(end);
        return std::abs(glm::dot(p,glm::normalize(glm::cross(start,glm::normalize(tangent)))))<=width;
    };
    const V a0=direction(x,y),a1=direction(x+h,y),b0=direction(x,y+h),b1=direction(x+h,y+h);
    return arc(a0,a1)||arc(b0,b1)||arc(a0,b0)||arc(a1,b1);
}
std::set<Key> Owners(const PlanetSettings &s,const Edit &e) {
    const auto physical=PlanetCollisionLevel(s);
    Require(physical>=4 && physical<=27 && s.segments<=cells,
            "Excavation needs at least four collision subdivisions and at most 64 visual segments.");
    const unsigned level=physical-1;
    const double pitch=Pitch(s.radius,level);
    Require(pitch>=.125 && pitch<=128 && e.radius>=pitch && e.radius<=64 &&
            e.radius<=s.radius*.0625 && glm::length(e.model)>.5*s.radius &&
            glm::length(e.model)<1.5*s.radius,
            "Use a radius at least one sample wide, up to 64 m and one sixteenth of the planet radius.");
    std::set<Key> owners;
    // Include the gradient stencil and an extra guard cell on every face.
    const double reach=e.radius+2*pitch;
    auto visit=[&](auto &self,Key tile)->void {
        if(!Touches(tile,e.model,reach))return;
        if(tile.level==level){
            owners.insert(tile);
            Require(owners.size()<=maxCopies,"Brush exceeds terrain coverage. Reduce the radius.");
            return;
        }
        for(unsigned i=0;i<4;++i)
            self(self,{tile.face,tile.level+1,2*tile.x+(i&1),2*tile.y+(i>>1)});
    };
    for(unsigned i=0;i<6;++i)visit(visit,{i,0,0,0});
    Require(!owners.empty(),"No geographic terrain below this brush.");
    return owners;
}
} // namespace

bool Shared(const Source &s) {
    return std::any_of(s.edits.begin(),s.edits.end(),[](auto &e){return e.sequence!=0;});
}
bool SameHistory(const Source &a,const Source &b) {
    auto i=a.edits.begin(),j=b.edits.begin();
    while(true) {
        while(i!=a.edits.end()&&!i->sequence)++i;
        while(j!=b.edits.end()&&!j->sequence)++j;
        if(i==a.edits.end()||j==b.edits.end())return i==a.edits.end()&&j==b.edits.end();
        if(!Same(*i++,*j++))return false;
    }
}
bool ValidCopy(const Source &s,const Edit &e) {
    if(!s.chart || s.samplesX!=cells+1 || s.samplesZ!=cells+1)return false;
    const auto &c=*s.chart;
    auto k=c.tile;
    if(!e.sequence || s.spacing!=Pitch(c.radius,k.level) ||
       !(glm::dot(PlanetSurface::Direction(k.face,0,0),e.model)>0) ||
       !(glm::length(e.model)>.5*c.radius && glm::length(e.model)<1.5*c.radius))return false;
    return e.point.y-e.radius>s.bottom && e.point.y+e.radius<s.top &&
           glm::length(e.point-Local(k,c.radius,e.model))<=.00001f &&
           Touches(k,e.model,e.radius+2*double(s.spacing));
}
bool Complete(const PlanetSettings &s,const Journals &journals,std::string &error) {
    try {
        struct Copies {Edit first;std::set<Key> missing;};
        std::map<unsigned,Copies> all;
        for(const auto &[tile,edits]:journals){
            unsigned last=0;
            for(const auto &e:edits)if(e.sequence){
                Require(e.sequence>last,"Reordered or duplicate geographic excavation.");
                last=e.sequence;
                auto [it,first]=all.try_emplace(last);
                auto &set=it->second;
                if(first)set={e,Owners(s,e)};
                Require(Same(set.first,e) && set.missing.erase(tile),
                        "A neighbouring patch carries a different excavation. Restore the matching terrain revision.");
            }
        }
        for(auto &[_,set]:all)
            Require(set.missing.empty(),"This would split a cave. Keep all affected patches together or undo the excavation.");
        return true;
    }catch(const std::exception &e){error=e.what();return false;}
}

bool Plan(const PlanetSurface &surface,const std::vector<V> &path,double radius,double depth,
          Edit::Kind kind,uint32_t last,Journals &output,std::string &error) {
    try {
        Require(!path.empty() && path.size()<=128 && std::isfinite(depth) && std::abs(depth)<=4096 &&
                radius>0 && radius<=64 && (kind==Edit::Kind::Remove || kind==Edit::Kind::Add),
                "Use a finite volume brush and a shorter stroke.");
        const auto &s=surface.settings;
        for(auto p:path)Require(std::abs(glm::length(p)-1)<1.e-7,"Aim at the planetary surface.");
        const double altitude=s.radius+surface.HeightAt(path.front())-depth;
        Journals staged;
        unsigned steps=0;
        auto place=[&](V d){
            Require(++steps<=256 && last!=UINT32_MAX,"Excavation stroke too long. Apply a shorter section.");
            Edit e{kind,{},float(radius),++last,d*altitude};
            for(auto k:Owners(s,e)){
                e.point=Local(k,s.radius,e.model);
                staged[k].push_back(e);
                Require(staged.size()<=maxCopies,"Too many terrain patches. Apply a shorter section.");
            }
        };
        place(path.front());
        for(size_t i=1;i<path.size();++i) {
            const V a=path[i-1],b=path[i];
            const double length=glm::length(b-a);
            if(length<1.e-14)continue;
            const double samples=std::ceil(altitude*length/(radius*.4));
            Require(length<1 && samples>0 && samples<=256,"Apply a shorter volume stroke.");
            for(unsigned j=1;j<=unsigned(samples);++j)
                place(glm::normalize(glm::mix(a,b,double(j)/samples)));
        }
        output.swap(staged);
        return true;
    }catch(const std::exception &e){error=e.what();return false;}
}

bool NewPatch(const PlanetSurface &surface,Key k,Source &out,std::string &error) {
    Source s;
    PlanetChart chart;
    if(!CreatePlanetChart(surface,k,cells,s,chart,error,true))return false;
    s.version=3;
    s.chart=std::move(chart);
    if(!PlanetGeography::Painted(surface.settings))s.layerColours[0]={.24f,.43f,.31f};
    if(!Validate(s,error))return false;
    out=std::move(s);
    return true;
}

unsigned TetFlip(const PlanetChart &c) {
    // The tetrahedra use diagonal 1->6 (-X,+Y,+Z). Orient both lateral
    // edges towards positive model axes even when chart axes swap/reverse.
    const auto axis=PlanetSurface::Direction(c.tile.face,0,0);
    auto sign=[&](int x,int y){return glm::dot(V(1),PlanetSurface::Direction(c.tile.face,x,y)*std::sqrt(2.)-axis);};
    return (sign(1,0)>0?1u:0u) | (sign(0,1)>0?4u:0u);
}
} // namespace TerrainV2::PlanetVolume
