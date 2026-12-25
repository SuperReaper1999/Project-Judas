#pragma once
#include "RoadGeometry.h"
#include "terrain/TerrainSource.h"

namespace RoadSpline {
// Station grading gives the broad shoulder. For a twisting strip, the
// triangles between stations are not coplanar. Bound each incident terrain
// vertex by the deck plane: linear interpolation then preserves clearance
// everywhere in the overlap, regardless of either mesh's diagonal.
inline bool ClearDeck(TerrainV2::Source& grid,const Bend& bend,glm::vec3 translation,
                      float clearance,std::string& error){
    const glm::dvec2 half=glm::dvec2(grid.samplesX-1,grid.samplesZ-1)*(.5*grid.spacing);
    const double spacing=grid.spacing;
    size_t budget=2000000;
    auto project=[](glm::dvec3 v){return glm::dvec2(v.x,v.z);};
    for(const auto* mesh:{&bend.surface,&bend.visual}){
        for(size_t i=0;i<mesh->indices.size();i+=3){
            auto vertex=[&](size_t k){
                return glm::dvec3(mesh->vertices[mesh->indices[i+k]].position)+glm::dvec3(translation);
            };
            const auto a=vertex(0),b=vertex(1),c=vertex(2);
            const auto n=glm::cross(b-a,c-a);
            if(!(n.y>1e-8)){
                error="Cannot grade a folded or vertical deck";
                return false;
            }
            const auto p=project(a),q=project(b),r=project(c);
            const auto lo=glm::max(glm::ivec2(0),glm::ivec2(glm::floor((glm::min(p,glm::min(q,r))+half)/spacing))-1);
            const auto hi=glm::min(glm::ivec2(grid.samplesX-1,grid.samplesZ-1),
                                  glm::ivec2(glm::ceil((glm::max(p,glm::max(q,r))+half)/spacing))+1);
            for(int z=lo.y;z<=hi.y;++z)for(int x=lo.x;x<=hi.x;++x){
                if(!budget--){error="Deck clearance budget exceeded";return false;}
                const auto v=glm::dvec2(x,z)*spacing-half;
                // The union of incident grid cells is a square of half-size
                // spacing. Test the two box axes and three triangle normals.
                if(glm::any(glm::lessThan(v+spacing,glm::min(p,glm::min(q,r)))) ||
                   glm::any(glm::greaterThan(v-spacing,glm::max(p,glm::max(q,r)))))continue;
                auto outside=[&](glm::dvec2 start,glm::dvec2 end){
                    const auto e=end-start;
                    return e.x*(v.y-start.y)-e.y*(v.x-start.x)>spacing*(std::abs(e.x)+std::abs(e.y));
                };
                if(outside(p,q)||outside(q,r)||outside(r,p))continue;
                const double limit=a.y-glm::dot(project(n),v-p)/n.y-clearance;
                if(!(limit>grid.bottom)){error="Deck clearance exceeds terrain depth";return false;}
                auto& h=grid.heights[size_t(z)*grid.samplesX+x];
                h=std::min(h,float(limit));
            }
        }
    }
    return true;
}
}
