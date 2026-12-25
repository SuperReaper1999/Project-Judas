#pragma once
#include "LakeBrush.h"
#include <limits>
#include "BasicWater.h"
#include <algorithm>
#include <cmath>

namespace LakeBrush {
struct Reach {
    glm::vec3 center;
    BasicWaterSettings water;
};

// Two inlets, one shared handle, one outlet. Intersect neighbouring bank
// lines once. Each arm shares its entire mouth edge with the central triangle.
inline bool Confluence(const Draft& d,const BasicWaterSettings& style,
                       std::vector<Reach>& out,std::string& error){
    if(d.points.size()!=4 || d.mode!=Draft::Mode::Basic){
        error="Basic Y needs two inlets, one join and one outlet, in that order.";return false;
    }
    const auto join=d.points[2];
    const float half=d.width*.5f;
    glm::vec2 dir[3],corner[3];
    int order[]={0,1,2};
    auto tip=[&](int i){return d.points[i==2?3:i];};
    for(int i:order){
        if(!(glm::distance(tip(i),join)>d.width)){
            error="Keep each arm longer than one river width.";return false;
        }
        dir[i]=glm::normalize(tip(i)-join);
    }
    std::sort(order,order+3,[&](int i,int j){
        return std::atan2(dir[i].y,dir[i].x)<std::atan2(dir[j].y,dir[j].x);
    });
    for(int k=0;k<3;++k){
        auto a=dir[order[k]],b=dir[order[(k+1)%3]];
        float cross=a.x*b.y-a.y*b.x;
        if(!(cross>.15f && glm::dot(a,b)<=.5f && (order[k]==2 || glm::dot(a,dir[2])<=-.4f))){
            error="Spread the inlets at least 60 degrees apart and aim the outlet between their downstream directions.";
            return false;
        }
        corner[k]=half*(a+b)/cross;
    }
    auto flow=[&](glm::vec2 v){return glm::vec3(v.x,0,v.y)*d.current;};
    for(int k=0;k<4;++k){
        auto s=style;
        s.waveAmplitude=0;
        s.flow=flow(dir[2]);
        s.blendDistance=0;
        s.mouthFlow={0,0,0};
        if(k==3)s.footprint={corner[0],corner[1],corner[2]};
        else {
            int i=order[k];
            auto side=half*glm::vec2(-dir[i].y,dir[i].x);
            auto end=tip(i)-join;
            s.footprint={corner[(k+2)%3],end-side,end+side,corner[k]};
            if(i!=2){
                s.mouthFlow=s.flow;
                s.flow=flow(-dir[i]);
                s.blendDistance=half;
            }
        }
        s.halfExtents={0,d.depth,0};
        for(auto p:s.footprint){
            s.halfExtents.x=std::max(s.halfExtents.x,std::abs(p.x));
            s.halfExtents.z=std::max(s.halfExtents.z,std::abs(p.y));
        }
        if(!ValidateBasicWater(s,error))return false;
        out.push_back({{join.x,d.level,join.y},std::move(s)});
    }
    return true;
}

// Signed distance to the nine exterior banks/caps only. No dam at any
// internal edge, including the three junction corners.
inline float ConfluenceDistance(const std::vector<Reach>& reaches,glm::vec2 p){
    float squared=std::numeric_limits<float>::max();
    bool inside=false;
    for(const auto& r:reaches){
        const auto& poly=r.water.footprint;
        bool hit=true;
        for(size_t i=0;i<poly.size();++i){
            hit &= glm::dot(r.water.EdgePlane(i),glm::vec3(p,1))>=-.0001f;
            if(poly.size()!=4 || i==3)continue;
            auto v=poly[i+1]-poly[i],w=p-poly[i];
            auto delta=w-v*glm::clamp(glm::dot(w,v)/glm::dot(v,v),0.f,1.f);
            squared=std::min(squared,glm::dot(delta,delta));
        }
        inside|=hit;
    }
    return inside?std::sqrt(squared):-std::sqrt(squared);
}
}
