#pragma once
#include "terrain/TerrainPairGrid.h"

namespace TerrainPair {
// Only heights are changed. Keep each tile's paint and metadata.
inline bool Split(TerrainV2::Source& a,TerrainV2::Source& b,glm::vec3 offset,
                  const TerrainV2::Source& grid,std::string& error){
    const auto x=a.samplesX,z=a.samplesZ;
    const size_t stride=offset.x!=0?x-1:(z-1)*grid.samplesX;
    const size_t first=offset.x<0 || offset.z<0?stride:0, second=stride-first;
    auto index=[&](size_t i){return i%x+(i/x)*grid.samplesX;};
    bool left=false,right=false;
    for(size_t i=0;i<a.heights.size();++i){
        left |= a.heights[i]!=grid.heights[first+index(i)];
        right |= b.heights[i]!=grid.heights[second+index(i)];
    }
    if(!left || !right){error="Only one tile changes. Choose one tile instead.";return false;}
    for(size_t i=0;i<a.heights.size();++i){
        a.heights[i]=grid.heights[first+index(i)];
        b.heights[i]=grid.heights[second+index(i)];
    }
    return true;
}
}
