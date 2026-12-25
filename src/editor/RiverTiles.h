#pragma once
#include "RiverBrush.h"
#include "TerrainPair.h"

namespace LakeBrush {
inline bool PairChannel(const Draft& d,glm::vec3 first,glm::vec3 second,
                        TerrainV2::Source& a,TerrainV2::Source& b,
                        const std::vector<Reach>& reaches,std::string& error){
    TerrainV2::Source grid;
    const auto offset=second-first;
    if(!TerrainPair::PairGrid(a,b,offset,grid,error))return false;
    const auto center=first+.5f*offset;
    const bool alongX=offset.x!=0;
    bool negative=false,positive=false;
    for(auto p:(d.confluence?d.points:Curve(d))){
        const float side=alongX?p.x-center.x:p.y-center.z;
        negative|=side<0;
        positive|=side>0;
    }
    if(!negative || !positive){
        error="Draw the river across the shared edge or choose one landscape.";
        return false;
    }
    return Channel(d,center,grid,reaches,error) &&
           TerrainPair::Split(a,b,offset,grid,error) && TerrainV2::Validate(b,error);
}
}
