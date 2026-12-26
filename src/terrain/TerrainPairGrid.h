#pragma once
#include "TerrainSource.h"
#include <algorithm>
#include <string>

namespace TerrainPair {
// A single temporary lattice gives both owners exactly the same sample at
// the seam, including shoulder weights and protection from either tile.
// Paint-sensitive edits also require matching layer definitions and edge weights.
inline bool PairGrid(const TerrainV2::Source& a,const TerrainV2::Source& b,glm::vec3 offset,
                     TerrainV2::Source& grid,std::string& error,bool matchPaint=false){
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
    if(matchPaint && (a.weights.size()!=x*z || b.weights.size()!=x*z ||
       a.layerTextures!=b.layerTextures || a.layerColours!=b.layerColours ||
       a.layerSurfaces!=b.layerSurfaces || a.materialDetail!=b.materialDetail)){
        error="Paired landscapes require matching paint layers.";
        return false;
    }
    grid=TerrainV2::Source{};
    grid.spacing=a.spacing;
    grid.samplesX=alongX?2*x-1:x;
    grid.samplesZ=alongZ?2*z-1:z;
    grid.bottom=std::max(a.bottom,b.bottom);
    grid.top=std::min(a.top,b.top);
    grid.heights.resize(grid.samplesX*grid.samplesZ);
    if(matchPaint)grid.weights.resize(grid.heights.size());
    const size_t stride=alongX?x-1:(z-1)*grid.samplesX;
    const size_t first=offset.x<0 || offset.z<0?stride:0, second=stride-first;
    auto index=[&](size_t i){return i%x+(i/x)*grid.samplesX;};
    for(size_t i=0;i<a.heights.size();++i){
        const auto j=first+index(i);
        grid.heights[j]=a.heights[i];
        if(matchPaint)grid.weights[j]=a.weights[i];
    }
    for(size_t i=0;i<b.heights.size();++i){
        const auto j=second+index(i);
        if(alongX?j%grid.samplesX==x-1:j/grid.samplesX==z-1){
            if(grid.heights[j]!=b.heights[i]){
                error="Shared edge heights differ. Align the tiles before shaping.";
                return false;
            }
            if(matchPaint && grid.weights[j]!=b.weights[i]){
                error="Landscape paint differs along the shared edge";
                return false;
            }
        }
        grid.heights[j]=b.heights[i];
        if(matchPaint)grid.weights[j]=b.weights[i];
    }
    auto half=offset*.5f;
    for(auto edit:a.edits){edit.point-=half;grid.edits.push_back(edit);}
    for(auto edit:b.edits){edit.point+=half;grid.edits.push_back(edit);}
    return true;
}

}

namespace TerrainPair {
// Scatter a validated PairGrid back to the original owners. Both copies of
// the shared sample read the very same index, even with a negative offset.
template<class Visit>
inline void ForSamples(const TerrainV2::Source& a,glm::vec3 offset,
                       const TerrainV2::Source& grid,Visit visit){
    const auto x=a.samplesX,z=a.samplesZ;
    const size_t stride=offset.x!=0?x-1:(z-1)*grid.samplesX;
    const size_t first=offset.x<0 || offset.z<0?stride:0, second=stride-first;
    auto index=[&](size_t i){return i%x+(i/x)*grid.samplesX;};
    for(size_t i=0;i<a.heights.size();++i)
        visit(i,first+index(i),second+index(i));
}

// Only heights are changed. Keep each tile's paint and metadata.
inline bool Split(TerrainV2::Source& a,TerrainV2::Source& b,glm::vec3 offset,
                  const TerrainV2::Source& grid,std::string& error){
    bool left=false,right=false;
    ForSamples(a,offset,grid,[&](size_t i,size_t first,size_t second){
        left |= a.heights[i]!=grid.heights[first];
        right |= b.heights[i]!=grid.heights[second];
    });
    if(!left || !right){error="Only one tile changes. Choose one tile instead.";return false;}
    ForSamples(a,offset,grid,[&](size_t i,size_t first,size_t second){
        a.heights[i]=grid.heights[first];
        b.heights[i]=grid.heights[second];
    });
    return true;
}
}
