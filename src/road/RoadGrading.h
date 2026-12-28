#pragma once
#include "RoadGeometry.h"
#include "terrain/TerrainSource.h"
#include <limits>

namespace RoadSpline {
struct Earthworks {
    unsigned cut=0, fill=0, protectedSamples=0;
};

// Points and section frames are already in the landscape's local coordinates.
// Resolve the nearest station first so overlapping shoulder footprints don't
// repeatedly blend the same sample, or spill into a bridge at its endpoints.
inline bool Grade(TerrainV2::Source& s,const Bend& bend,const Profile& profile,
                  float shoulder,float clearance,Earthworks& stats,std::string& error,
                  std::vector<unsigned char>* footprint=nullptr, std::vector<float>* strengths=nullptr) {
    if(s.chart || s.storage || s.heights.size()!=size_t(s.samplesX)*s.samplesZ ||
       !(shoulder>=0 && shoulder<=20 && clearance>=.02f && clearance<=1)){
        error="Use an ordinary editable landscape and valid grading dimensions.";
        return false;
    }
    struct Candidate {
        float distance=std::numeric_limits<float>::infinity(),height=0,weight=0;
        bool protect=false;
    };
    std::vector<Candidate> nearest(s.heights.size());
    glm::vec2 half=glm::vec2(s.samplesX-1,s.samplesZ-1)*(.5f*s.spacing);
    const glm::ivec2 limit(s.samplesX-1,s.samplesZ-1);
    auto xz=[](glm::vec3 p){return glm::vec2(p.x,p.z);};
    // Bound expensive, densely sampled routes before publishing any edits.
    size_t remaining=16000000;
    auto visit=[&](glm::vec2 a,glm::vec2 b,float radius,auto callback){
        auto lo=glm::clamp(glm::floor((glm::min(a,b)+half-radius)/s.spacing),glm::vec2(0),glm::vec2(limit));
        auto hi=glm::clamp(glm::ceil((glm::max(a,b)+half+radius)/s.spacing),glm::vec2(0),glm::vec2(limit));
        size_t area=size_t(hi.x-lo.x+1)*size_t(hi.y-lo.y+1);
        if(area>remaining){error="Grade covers too many samples. Split the route or narrow the blend.";return false;}
        remaining-=area;
        for(int z=int(lo.y);z<=int(hi.y);++z)
            for(int x=int(lo.x);x<=int(hi.x);++x)
                callback(nearest[size_t(z)*s.samplesX+x],glm::vec2(x,z)*s.spacing-half);
        return true;
    };
    // Keep the support samples of excavations (including culverts) intact.
    for(const auto& edit:s.edits){
        auto center=xz(edit.point);
        float radius=edit.radius+1.5f*s.spacing;
        if(!visit(center,center,radius,[&](Candidate& c,glm::vec2 p){
            if(glm::distance(center,p)<=radius)c.protect=true;
        }))return false;
    }
    for(size_t i=1;i<bend.rows.size();++i){
        auto& a=bend.rows[i-1];
        auto& b=bend.rows[i];
        auto start=xz(a.center),end=xz(b.center),v=end-start;
        float radius=std::max(a.scale,b.scale)*profile.width*.5f+profile.walk+s.spacing+shoulder;
        if(!visit(start,end,radius,[&](Candidate& c,glm::vec2 p){
            auto t=glm::clamp(glm::dot(p-start,v)/glm::dot(v,v),0.f,1.f);
            auto offset=p-(start+t*v);
            float distance=glm::length(offset);
            if(distance>radius || c.protect)return;
            if(b.skipGrade && distance<=glm::mix(a.scale,b.scale,t)*profile.width*.5f+profile.walk){
                c.protect=true;
                return;
            }
            if(distance>=c.distance)return;
            c.distance=distance;
            c.weight=0;
            if(b.skipGrade)return;
            auto across=glm::mix(a.right,b.right,t);
            float projection=glm::length(xz(across));
            float edge=(glm::mix(a.scale,b.scale,t)*profile.width*.5f+profile.walk)*projection;
            // Include neighbouring vertices under the edge of the rendered
            // strip. Otherwise an uphill grid triangle can pierce the road.
            float margin=distance-edge-s.spacing;
            if(margin>shoulder)return;
            c.weight=margin<=0?1.f:1.f-glm::smoothstep(0.f,shoulder,margin);
            float lateral=glm::dot(offset,xz(across))/(projection*projection);
            c.height=glm::mix(a.center.y,b.center.y,t)+across.y*lateral-clearance;
        }))return false;
    }
    stats={};
    if(footprint)footprint->assign(nearest.size(),0);
    if(strengths)strengths->assign(nearest.size(),0);
    for(size_t i=0;i<nearest.size();++i){
        auto& c=nearest[i];
        if(c.protect){++stats.protectedSamples;continue;}
        if(c.weight<=0)continue;
        if(footprint)(*footprint)[i]=1;
        if(strengths)(*strengths)[i]=c.weight;
        float old=s.heights[i],value=glm::mix(old,c.height,c.weight);
        if(!(value>s.bottom && value<s.top)){
            error="Road grade exceeds landscape height limits.";return false;
        }
        if(value>old)++stats.fill;
        if(value<old)++stats.cut;
        s.heights[i]=value;
    }
    // A geographic grade reserves its footprint even on perfectly level ground.
    // An empty/protected footprint and an ordinary no-op tile edit still fail.
    if(!stats.cut && !stats.fill && (!footprint || std::find(footprint->begin(),footprint->end(),1)==footprint->end())){
        error="No terrain changes. Check the route and protected spans.";return false;}
    return true;
}
}
