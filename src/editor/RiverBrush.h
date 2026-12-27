#pragma once
#include "RiverConfluence.h"
#include "BasicWater.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace LakeBrush {
inline std::vector<glm::vec2> Curve(const Draft& d){
    std::vector<glm::vec2> curve;
    const auto& p=d.points;
    if(p.empty())return curve;
    for(size_t i=1;i<p.size();++i){
        auto a=p[i-1], b=p[i];
        auto m=i>1?(b-p[i-2])*.5f:b-a;
        auto n=i+1<p.size()?(p[i+1]-a)*.5f:b-a;
        for(int j=0;j<3;++j){
            float t=j/3.f,u=1-t;
            curve.push_back((1+2*t)*u*u*a+t*u*u*m+t*t*(1+2*u)*b-t*t*u*n);
        }
    }
    curve.push_back(p.back());
    return curve;
}

// Cumulative distance along the same sampled centreline as the two banks.
// The first third is a level head pool. Seed only that part of the ribbon.
// The rest drops along the channel, including around corners.
struct RiverRun {
    std::vector<float> metres;
    explicit RiverRun(const Draft& d) {
        if(!d.Release())return;
        const auto path=Curve(d);
        metres.resize(path.size());
        for(size_t i=1;i<path.size();++i)metres[i]=metres[i-1]+glm::distance(path[i],path[i-1]);
    }
    float Head()const{return metres.back()/3;}
    float InitialPart(size_t i)const{
        // Avoid an extra zero-length bank edge when the cutoff is a
        // sampled spline point (including the simple two-point case).
        const float tolerance=metres.back()*1e-6f;
        if(Head()<=metres[i]+tolerance)return 0;
        if(Head()>=metres[i+1]-tolerance)return 1;
        return (Head()-metres[i])/(metres[i+1]-metres[i]);
    }
    float Drop(size_t i,float t)const{
        float s=glm::mix(metres[i],metres[i+1],t);
        return glm::clamp((s-Head())/(metres.back()-Head()),0.f,1.f);
    }
};

inline bool Ribbon(const Draft& d,const BasicWaterSettings& style,std::vector<Reach>& out,std::string& error){
    out.clear();
    if(d.points.size()<2 || d.points.size()>9 || !(d.width>=1 && d.width<=200 &&
       d.current>=0 && d.current<=20 && d.bank<=d.width*.5f && d.depth>=.25f &&
       d.depth<=50 && std::isfinite(d.level))){
        error="Draw 2–9 points. Bank width must fit within half the river width.";return false;
    }
    if(d.headwater && (d.confluence || !(d.fall>=0 && d.fall<=50))){
        error="Choose one spline and a bed fall of 0–50 m for a headwater release.";return false;
    }
    if(d.confluence)return Confluence(d,style,out,error);
    auto path=Curve(d);
    std::vector<glm::vec2> left,right;
    for(size_t i=0;i<path.size();++i){
        auto a=i?path[i]-path[i-1]:path[1]-path[0];
        auto b=i+1<path.size()?path[i+1]-path[i]:a;
        if(!(glm::length(a)>.05f && glm::length(b)>.05f)){
            error="Separate the river points.";return false;
        }
        a=glm::normalize(a);b=glm::normalize(b);
        if(glm::dot(a,b)<.5f){error="Use a gentler bend.";return false;}
        auto t=(a+b)*(d.width*.5f/(1+glm::dot(a,b)));
        glm::vec2 side(-t.y,t.x);
        left.push_back(path[i]+side);
        right.push_back(path[i]-side);
        if(!i)continue;
        auto mid=(path[i]+path[i-1])*.5f;
        auto s=style;
        s.waveAmplitude=0;
        s.flow={a.x*d.current,0,a.y*d.current};
        s.footprint={right[i-1]-mid,right[i]-mid,left[i]-mid,left[i-1]-mid};
        s.halfExtents={0,d.depth,0};
        for(auto p:s.footprint){
            s.halfExtents.x=std::max(s.halfExtents.x,std::abs(p.x));
            s.halfExtents.z=std::max(s.halfExtents.z,std::abs(p.y));
        }
        if(!ValidateBasicWater(s,error)){error="Bend folds the river. Reduce width or smooth the curve.";return false;}
        // Separating axis test against earlier non-adjacent reaches.
        Reach next{{mid.x,d.level,mid.y},s};
        auto separated=[](const Reach& u,const Reach& v){
            auto delta=v.center-u.center;
            for(unsigned k=0;k<4;++k){
                auto plane=u.water.EdgePlane(k);
                bool outside=true;
                for(auto p:v.water.footprint)
                    outside &= glm::dot(plane,glm::vec3(p.x+delta.x,p.y+delta.z,1))<0;
                if(outside)return true;
            }
            return false;
        };
        for(size_t j=0;j+1<out.size();++j)
            if(!separated(out[j],next) && !separated(next,out[j])){
                error="River crosses itself.";return false;
            }
        out.push_back(std::move(next));
    }
    return true;
}

// The bank needs the same dry rim in preview and in the final carve.
// Joined reaches share one outer boundary, including across a tile edge.
inline void BankBounds(const Draft& d,glm::vec3 terrain,const std::vector<Reach>& reaches,
                       size_t i,glm::vec2& origin,glm::vec2& half){
    const auto& r=reaches[i];
    const auto delta=r.center-terrain;
    origin={delta.x,delta.z};
    half={r.water.halfExtents.x,r.water.halfExtents.z};
    if(!d.confluence)return;
    glm::vec2 low=origin,high=origin;
    for(const auto& arm:reaches)for(auto p:arm.water.footprint){
        auto offset=arm.center-terrain;
        auto v=glm::vec2(offset.x,offset.z)+p;
        low=glm::min(low,v);high=glm::max(high,v);
    }
    origin=(low+high)*.5f;
    half=(high-low)*.5f;
}

// Only the outside banks and two end caps slope. Internal joints stay submerged.
template<class Source>
bool Channel(const Draft& d,glm::vec3 terrain,Source& source,const std::vector<Reach>& reaches,std::string& error){
    float cell=source.spacing;
    if(!(d.bank>=cell)){error="Bank width must be at least one terrain cell.";return false;}
    glm::vec2 span=glm::vec2(source.samplesX-1,source.samplesZ-1)*(.5f*cell);
    RiverRun run(d);
    if(d.Release() && (run.metres.size()!=reaches.size()+1 || run.Head()<d.bank+std::max(d.cell,cell))){
        error="Lengthen the river so the first third has room for the inlet bank and water.";return false;
    }
    std::vector<float> distance(source.heights.size(),-2*cell);
    std::vector<float> drop;
    if(d.Release())drop.resize(distance.size());
    for(size_t i=0;i<reaches.size();++i){
        const auto& r=reaches[i];
        auto delta=r.center-terrain;
        if(i && d.confluence)break;
        glm::vec2 origin,half;
        BankBounds(d,terrain,reaches,i,origin,half);
        auto bounds=half+2.f*cell;
        if(glm::any(glm::greaterThan(glm::abs(origin)+bounds,span))){
            error="Move the river inward or reduce its width to leave room for the banks.";return false;
        }
        auto lo=glm::max(glm::ivec2(0),glm::ivec2(glm::floor((span+origin-bounds)/cell)));
        auto hi=glm::min(glm::ivec2(source.samplesX-1,source.samplesZ-1),
                         glm::ivec2(glm::ceil((span+origin+bounds)/cell)));
        if(d.confluence){
            for(int z=lo.y;z<=hi.y;++z)for(int x=lo.x;x<=hi.x;++x)
                distance[z*source.samplesX+x]=ConfluenceDistance(reaches,glm::vec2(x,z)*cell-span-glm::vec2(delta.x,delta.z));
            break;
        }
        auto a=r.water.EdgePlane(0),b=r.water.EdgePlane(1);
        auto c=r.water.EdgePlane(2),e=r.water.EdgePlane(3);
        for(int z=lo.y;z<=hi.y;++z)for(int x=lo.x;x<=hi.x;++x){
            auto p=glm::vec3(glm::vec2(x,z)*cell-span-origin,1);
            float start=glm::dot(e,p),end=glm::dot(b,p);
            if((i && start<-.0001f) || (i+1<reaches.size() && end<-.0001f))continue;
            float side=std::min(glm::dot(a,p),glm::dot(c,p));
            if(!i)side=std::min(side,start);
            if(i+1==reaches.size())side=std::min(side,end);
            const auto index=z*source.samplesX+x;
            if(side<=distance[index])continue;
            distance[index]=side;
            if(!drop.empty()){
                // Distances from the two shared cut planes pin the fall
                // exactly on each mitre, even away from the centreline.
                float along=start<=0?0.f:end<=0?1.f:start/(start+end);
                drop[index]=d.fall*run.Drop(i,along);
            }
        }
    }
    bool bottom=false;
    for(size_t i=0;i<distance.size();++i){
        float t=distance[i];
        if(t<=-2*cell)continue;
        bottom|=t>=d.bank;
        float bed=d.level-terrain.y-d.depth*glm::clamp(t/d.bank,-.25f,1.f);
        if(!drop.empty())bed-=drop[i];
        source.heights[i]=glm::mix(bed,source.heights[i],glm::smoothstep(cell,2*cell,-t));
    }
    if(!bottom)error="Widen or lengthen the river to reach full depth.";
    return bottom;
}
}
