#pragma once
#include "TerrainSource.h"
#include <algorithm>
#include <string>

namespace TerrainPair {
// A single temporary lattice gives both owners exactly the same sample at
// the seam, including shoulder weights and protection from either tile.
inline bool PairGrid(const TerrainV2::Source& a,const TerrainV2::Source& b,glm::vec3 offset,
                     TerrainV2::Source& grid,std::string& error){
    const unsigned x=a.samplesX,z=a.samplesZ;
    if(x<2 || z<2 || x>513 || z>513 || x!=b.samplesX || z!=b.samplesZ ||
       a.spacing!=b.spacing || !(a.spacing>0) || a.chart || b.chart || a.storage || b.storage ||
       a.heights.size()!=x*z || b.heights.size()!=x*z){
        error="Use two editable planar tiles with identical grids up to 513 x 513.";
        return false;
    }
    const bool alongX=offset.z==0 && std::abs(offset.x)==(x-1)*a.spacing;
    const bool alongZ=offset.x==0 && std::abs(offset.z)==(z-1)*a.spacing;
    if(offset.y!=0 || !(alongX || alongZ)){
        error="Tiles must share a full edge at the same base elevation.";
        return false;
    }
    grid=TerrainV2::Source{};
    grid.spacing=a.spacing;
    grid.samplesX=alongX?2*x-1:x;
    grid.samplesZ=alongZ?2*z-1:z;
    grid.bottom=std::max(a.bottom,b.bottom);
    grid.top=std::min(a.top,b.top);
    grid.heights.resize(grid.samplesX*grid.samplesZ);
    const size_t stride=alongX?x-1:(z-1)*grid.samplesX;
    const size_t first=offset.x<0 || offset.z<0?stride:0, second=stride-first;
    auto index=[&](size_t i){return i%x+(i/x)*grid.samplesX;};
    for(size_t i=0;i<a.heights.size();++i)grid.heights[first+index(i)]=a.heights[i];
    for(size_t i=0;i<b.heights.size();++i){
        const auto j=second+index(i);
        if((alongX?j%grid.samplesX==x-1:j/grid.samplesX==z-1) && grid.heights[j]!=b.heights[i]){
            error="Shared edge heights differ. Align the tiles before shaping.";
            return false;
        }
        grid.heights[j]=b.heights[i];
    }
    auto half=offset*.5f;
    for(auto edit:a.edits){edit.point-=half;grid.edits.push_back(edit);}
    for(auto edit:b.edits){edit.point+=half;grid.edits.push_back(edit);}
    return true;
}

}
