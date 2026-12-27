#pragma once
#include "planet/PlanetGeography.h"
#include <cmath>
#include <tuple>

// Shared by the original ground pages and the reversible construction layers.
namespace PlanetLattice {
using V=glm::dvec3;
using Node=PlanetFeature::Node;
constexpr unsigned Side=32, Stride=Side+1;
constexpr size_t WorkSamples=1024*1024, PageBytes=32*1024*1024;

inline unsigned LevelFor(const PlanetSettings &s) {
    unsigned level=0;
    while(level<26 && 2*s.radius/std::ldexp(double(Side),int(level))>.5) ++level;
    return level;
}
inline V Direction(const Node &n, unsigned span) {
    return PlanetSurface::Direction(n.face,2.*n.x/span-1,2.*n.y/span-1);
}
inline bool Before(const Node &a,const Node &b) {
    return std::tie(a.face,a.y,a.x)<std::tie(b.face,b.y,b.x);
}

// A shared edge is stored on the face chosen by Locate's stable tie rule.
// Publish its exact bits to *all* incident pages, including the flipped edge
// on another face. This also covers the three charts at a cube corner.
template<class F>
void Scatter(const Node &p,unsigned level,F emit) {
    const unsigned span=Side<<level;
    auto face=[&](unsigned f,unsigned x,unsigned y){
        for(unsigned i=0;i<=unsigned(x && x%Side==0);++i)
            for(unsigned j=0;j<=unsigned(y && y%Side==0);++j) {
                unsigned tx=x/Side-i,ty=y/Side-j;
                if(tx<(1u<<level) && ty<(1u<<level))
                    emit(PlanetTileKey{f,level,tx,ty},x-tx*Side,y-ty*Side);
            }
    };
    face(p.face,p.x,p.y);
    if(p.x && p.y && p.x<span && p.y<span)return;
    const V d=Direction(p,span);
    for(unsigned f=0;f<6;++f) {
        if(f==p.face || glm::dot(d,PlanetSurface::Direction(f,0,0))!=std::abs(d[p.face/2]))continue;
        auto uv=PlanetSurface::FaceCoordinates(f,d);
        face(f,unsigned(std::llround((uv.x+1)*.5*span)),unsigned(std::llround((uv.y+1)*.5*span)));
    }
}

} // namespace PlanetLattice
