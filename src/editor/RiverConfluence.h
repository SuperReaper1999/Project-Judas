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
    bool internalEnd=false;
};

// Two inlets, one shared handle, one outlet. Intersect neighbouring bank
// lines once. Each arm shares its entire mouth edge with the central triangle.
inline bool MakeJoin(const Draft& d,const BasicWaterSettings& style,
                       std::vector<Reach>& out,std::string& error){
    if(d.points.size()!=4){
        error="A Y needs two inlets, one join and one outlet, in that order.";return false;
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
    const auto start=out.size();
    out.resize(start+4);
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
        // Linked recipes bind entities by role, independent of angular sort.
        const int slot=d.linked && k<3 ? order[k] : k;
        out[start+slot]={{join.x,d.level,join.y},std::move(s)};
    }
    return true;
}

inline bool Confluence(const Draft& d,const BasicWaterSettings& style,
                       std::vector<Reach>& out,std::string& error){
    if(!d.linked)return MakeJoin(d,style,out,error);
    if(d.points.size()!=6){
        error="Place two inlets, both joins, the third inlet and the outlet.";return false;
    }
    // Fixed node slots A,B,J1,J2,C,D. Both joins read the same J1/J2 handles.
    Draft part=d;
    part.points.resize(4);
    if(!MakeJoin(part,style,out,error))return false;
    part.points={d.points[2],d.points[4],d.points[3],d.points[5]};
    if(!MakeJoin(part,style,out,error))return false;
    // Trim J2's first inlet to J1's outlet mouth. Discard the construction
    // arm so exactly one connector owns both the water and its current.
    const auto& mouth=out[2].water.footprint;
    auto& link=out[4];
    auto& w=link.water;
    auto shift=d.points[2]-d.points[3];
    w.footprint[1]=mouth[3]+shift;
    w.footprint[2]=mouth[0]+shift;
    for(int i:{1,2}){
        auto p=w.footprint[i];
        if(glm::dot(w.EdgePlane(3),glm::vec3(p,1))<w.blendDistance){
            error="Move the joins farther apart to leave room for the current transition.";return false;
        }
        w.halfExtents.x=std::max(w.halfExtents.x,std::abs(p.x));
        w.halfExtents.z=std::max(w.halfExtents.z,std::abs(p.y));
    }
    if(!ValidateBasicWater(w,error))return false;
    link.internalEnd=true;
    out.erase(out.begin()+2);
    // Only the two groups of exterior arms can cross one another.
    auto separate=[](const Reach& a,const Reach& b){
        auto delta=b.center-a.center;
        for(size_t i=0;i<a.water.footprint.size();++i){
            auto plane=a.water.EdgePlane(i);
            bool outside=true;
            for(auto v:b.water.footprint)
                outside &= glm::dot(plane,glm::vec3(v.x+delta.x,v.y+delta.z,1))<-.001f;
            if(outside)return true;
        }
        return false;
    };
    for(int i=0;i<3;++i)for(int j=4;j<7;++j)
        if(!separate(out[i],out[j]) && !separate(out[j],out[i])){
            error="Separate the branches. Crossings and loops are unsupported.";return false;
        }
    return true;
}

inline bool ExteriorBank(const Reach& r,size_t edge){
    return r.water.footprint.size()==4 && edge!=3 && !(r.internalEnd && edge==1);
}

// The same directed banks used by the bed form one exterior cycle. Omit
// junction triangles, shared mouths and both ends of the internal link.
inline bool JoinedOutline(const std::vector<Reach>& reaches,std::vector<glm::vec2>& loop){
    struct Bank { glm::vec2 a,b; };
    std::vector<Bank> edges;
    for(const auto& r:reaches){
        auto base=glm::vec2(r.center.x,r.center.z);
        const auto& p=r.water.footprint;
        for(size_t i=0;i<p.size();++i)
            if(ExteriorBank(r,i))edges.push_back({base+p[i],base+p[i+1]});
    }
    if(edges.size()!=9 && edges.size()!=14)return false;
    loop.clear();
    auto next=edges.front().a;
    while(!edges.empty()){
        auto found=edges.end();
        for(auto it=edges.begin();it!=edges.end();++it){
            if(glm::distance(it->a,next)>.001f)continue;
            if(found!=edges.end())return false;
            found=it;
        }
        if(found==edges.end())return false;
        loop.push_back(found->a);
        next=found->b;
        edges.erase(found);
        if(edges.empty()!=(glm::distance(next,loop.front())<=.001f))return false;
    }
    return true;
}

// Signed distance to exterior banks and caps only, relative to the first join.
inline float ConfluenceDistance(const std::vector<Reach>& reaches,glm::vec2 p){
    float squared=std::numeric_limits<float>::max();
    bool inside=false;
    for(const auto& r:reaches){
        auto delta=r.center-reaches.front().center;
        auto local=p-glm::vec2(delta.x,delta.z);
        const auto& poly=r.water.footprint;
        bool hit=true;
        for(size_t i=0;i<poly.size();++i){
            hit &= glm::dot(r.water.EdgePlane(i),glm::vec3(local,1))>=-.0001f;
            if(!ExteriorBank(r,i))continue;
            auto v=poly[i+1]-poly[i],w=local-poly[i];
            auto delta=w-v*glm::clamp(glm::dot(w,v)/glm::dot(v,v),0.f,1.f);
            squared=std::min(squared,glm::dot(delta,delta));
        }
        inside|=hit;
    }
    return inside?std::sqrt(squared):-std::sqrt(squared);
}
}
