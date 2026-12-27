#pragma once
#include "RiverBrush.h"

namespace LakeBrush {
// Express the beach as an ordered graph (along shore, distance seaward).
// These orthonormal axes preserve winding on all four edges.
inline glm::vec2 SeaDirection(int edge){
    constexpr glm::vec2 directions[]={{0,-1},{0,1},{-1,0},{1,0}};
    return directions[edge];
}

template<class Source>
bool Coast(const Draft& d,glm::vec3 terrain,Source& source,const BasicWaterSettings& style,
           std::vector<Reach>& out,std::string& error){
    out.clear();
    const float cell=source.spacing;
    if(d.edge<0 || d.edge>3 || d.points.size()<2 || d.points.size()>16 ||
       !(d.bank>=cell && d.bank<=100 && d.depth>=.25f && d.depth<=50 && std::isfinite(d.level))){
        error="Draw 2–16 shore points. Beach width must be at least one cell.";return false;
    }
    if(d.shelf!=0 && !(d.shelf>=cell && d.shelf<=d.bank-cell)){
        error="Leave at least one terrain cell for the shelf and one for the deeper slope.";return false;
    }
    const auto sea=SeaDirection(d.edge);
    const glm::vec2 along(sea.y,-sea.x),origin(terrain.x,terrain.z);
    const auto span=.5f*cell*glm::vec2(source.samplesX-1,source.samplesZ-1);
    const float limit=std::abs(glm::dot(span,along)),farEdge=std::abs(glm::dot(span,sea));
    auto local=[&](glm::vec2 p){return glm::vec2(glm::dot(p,along),glm::dot(p,sea));};
    auto world=[&](float u,float v){return origin+along*u+sea*v;};
    std::vector<glm::vec2> shore;
    for(auto p:d.points){
        auto q=local(p-origin);
        if(!(std::abs(q.x)<=limit && q.y>=-farEdge+2*cell && q.y<=farEdge-d.bank)){
            error="Keep points on the tile with room for a dry rim and full depth offshore.";return false;
        }
        if(d.mode==Draft::Mode::Advanced && d.runup>0 &&
           (!(d.cell>=.05f) || std::ceil((farEdge-q.y+d.runup)/d.cell)*d.cell>2*farEdge+.0001f)){
            error="The run-up grid needs more dry land. Shorten the distance or move the shoreline seawards.";
            return false;
        }
        shore.push_back(q);
    }
    if(shore.back().x<shore.front().x)std::reverse(shore.begin(),shore.end());
    for(size_t i=1;i<shore.size();++i)
        if(!(shore[i].x-shore[i-1].x>=cell)){
            error="Draw across the tile without doubling back. Space points at least one cell apart.";return false;
        }
    // Fit end controls to the side boundaries. Keep a stable number of
    // reaches when editing a control exactly on the tile border.
    shore.front().x=-limit;
    shore.back().x=limit;
    for(size_t i=1;i<shore.size();++i){
        auto a=shore[i-1],b=shore[i];
        auto mid=world((a.x+b.x)*.5f,(std::min(a.y,b.y)+farEdge)*.5f);
        auto s=style;
        s.flow=glm::vec3(0);
        s.waveAmplitude=0;
        s.footprint={world(a.x,a.y)-mid,world(b.x,b.y)-mid,
                     world(b.x,farEdge)-mid,world(a.x,farEdge)-mid};
        s.halfExtents={0,d.depth,0};
        for(auto p:s.footprint){
            s.halfExtents.x=std::max(s.halfExtents.x,std::abs(p.x));
            s.halfExtents.z=std::max(s.halfExtents.z,std::abs(p.y));
        }
        if(!ValidateBasicWater(s,error))return false;
        out.push_back({{mid.x,d.level,mid.y},std::move(s)});
    }
    for(unsigned z=0;z<source.samplesZ;++z)for(unsigned x=0;x<source.samplesX;++x){
        auto p=local(glm::vec2(x,z)*cell-span);
        size_t i=1;
        while(i+1<shore.size() && p.x>shore[i].x)++i;
        auto a=shore[i-1],b=shore[i];
        float distance=p.y-glm::mix(a.y,b.y,(p.x-a.x)/(b.x-a.x));
        if(distance<=-2*cell)continue;
        float target=d.level-terrain.y-d.depth*glm::clamp(distance/d.bank,-.25f,1.f);
        // Retain the authored waterline, landward rim and full-depth edge.
        // A wading shelf reserves the inner part of the bank for a gentle
        // descent. Both the fluid solids and walking surface use this bed.
        if(d.shelf>0 && distance>0){
            const float shallow=std::min(.4f,d.depth*.25f);
            const float drop=distance<=d.shelf ? shallow*distance/d.shelf :
                glm::mix(shallow,d.depth,glm::clamp((distance-d.shelf)/(d.bank-d.shelf),0.f,1.f));
            target=d.level-terrain.y-drop;
        }
        auto& height=source.heights[z*source.samplesX+x];
        height=glm::mix(target,height,glm::smoothstep(cell,2*cell,-distance));
    }
    return true;
}
}
