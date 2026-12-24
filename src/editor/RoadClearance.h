#pragma once
#include "RoadGeometry.h"
#include "terrain/TerrainSource.h"
#include <array>
#include <glm/gtc/quaternion.hpp>
#include <limits>

namespace RoadSpline {
// Clip the actual contact triangles to both terrain faces in each cell.
// Height difference is affine on each intersection, so its minimum occurs
// at a polygon vertex, including crossings between the two meshes' edges.
inline bool MinimumGap(const TerrainV2::Source& s,const MeshData& mesh,glm::vec3 origin,
                       glm::quat inverse,double& gap,std::string& error){
    if(s.chart || s.storage || !s.edits.empty() || s.samplesX<2 || s.samplesZ<2 ||
       s.heights.size()!=size_t(s.samplesX)*s.samplesZ || !(s.spacing>0)){
        error="Clearance needs planar terrain without volume edits.";return false;
    }
    using Point=glm::dvec3;
    const Point limit(s.samplesX-1,0,s.samplesZ-1);
    gap=std::numeric_limits<double>::infinity();
    size_t budget=1000000;
    for(size_t i=0;i+2<mesh.indices.size();i+=3){
        Point tri[3],lo=limit,hi(0);
        for(int k=0;k<3;++k){
            auto p=glm::dquat(inverse)*(Point(mesh.vertices[mesh.indices[i+k]].position)+Point(origin));
            p.x=p.x/s.spacing+limit.x*.5;
            p.z=p.z/s.spacing+limit.z*.5;
            if(!(p.x>=0 && p.z>=0 && p.x<=limit.x && p.z<=limit.z && std::isfinite(p.y))){
                error="Part of the road lies outside the selected terrain. Check edges and ends.";return false;
            }
            tri[k]=p;
            lo=glm::min(lo,p);
            hi=glm::max(hi,p);
        }
        for(int z=std::min(int(lo.z),int(limit.z)-1);z<=int(hi.z) && z<int(limit.z);++z)
        for(int x=std::min(int(lo.x),int(limit.x)-1);x<=int(hi.x) && x<int(limit.x);++x){
            if(!budget--){error="Clearance exceeds one million triangle-cell checks. Split the route.";return false;}
            const auto at=size_t(z)*s.samplesX+x;
            for(bool upper:{false,true}){
                std::array<Point,8> poly{},next{};
                int count=3;
                for(int k=0;k<3;++k){
                    auto p=tri[k]-Point(x,0,z);
                    poly[k]=upper?Point(1-p.x,p.y,1-p.z):p;
                }
                auto clip=[&](auto distance){
                    int n=0;
                    for(int k=0;k<count;++k){
                        const auto a=poly[k],b=poly[(k+1)%count];
                        const double u=distance(a),v=distance(b);
                        if(u>=0)next[n++]=a;
                        if((u<0 && v>0)||(v<0 && u>0))next[n++]=glm::mix(a,b,u/(u-v));
                    }
                    poly=next;
                    count=n;
                };
                clip([](Point p){return p.x;});
                clip([](Point p){return p.z;});
                clip([](Point p){return 1-p.x-p.z;});
                const double h=s.heights[at+(upper?s.samplesX+1:0)];
                const double dx=s.heights[at+(upper?s.samplesX:1)]-h;
                const double dz=s.heights[at+(upper?1:s.samplesX)]-h;
                for(int k=0;k<count;++k){
                    auto p=poly[k];
                    gap=std::min(gap,p.y-(h+p.x*dx+p.z*dz));
                }
            }
        }
    }
    if(!std::isfinite(gap)){error="No road surface to check.";return false;}
    return true;
}
}
