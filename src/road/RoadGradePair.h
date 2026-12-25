#pragma once
#include "RoadGrading.h"
#include "terrain/TerrainPairGrid.h"

namespace RoadSpline {
using TerrainPair::PairGrid;
inline bool GradePair(TerrainV2::Source& a,TerrainV2::Source& b,glm::vec3 offset,
                      const Bend& firstLocal,const Profile& profile,float shoulder,
                      float clearance,Earthworks& stats,std::string& error){
    TerrainV2::Source grid;
    if(!PairGrid(a,b,offset,grid,error))return false;
    const auto half=offset*.5f;
    Bend local;
    local.rows=firstLocal.rows;
    for(auto& row:local.rows)row.center-=half;
    if(!Grade(grid,local,profile,shoulder,clearance,stats,error))return false;
    return TerrainPair::Split(a,b,offset,grid,error);
}
}
