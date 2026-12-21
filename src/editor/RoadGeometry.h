#pragma once
#include "MeshData.h"
#include <algorithm>
#include <array>
#include <cmath>

// CPU only. Render strips and contact surface share exactly the same stations.
namespace RoadSpline {
struct Station {
    glm::vec3 center, right;
    float distance;
};
struct Bend {
    std::vector<Station> rows;
    MeshData visual, surface;
};

inline bool Generate(const std::vector<glm::vec3>& points, float width, Bend& out, std::string& error, bool preview=false) {
    auto fail = [&](const char* why) { error = why; return false; };
    if (points.size()<2 || points.size()>256 || !(width>=4 && width<=16))
        return fail("Use 2-256 points and a width of 4-16 metres.");
    for (auto p:points)
        if (!(glm::length(p)<100000)) return fail("Point outside the local authoring range.");
    Bend road;
    auto& rows=road.rows;
    auto sample=[&](glm::vec3 p, glm::vec3 tangent) {
        auto across=glm::cross(tangent,glm::vec3(0,1,0));
        if (glm::length(across)<.001f || rows.size()>=4096) return false;
        float distance=0;
        if (!rows.empty()) {
            auto step=p-rows.back().center;
            float length=glm::length(step);
            if (length<.001f || std::abs(step.y)>.5f*length) return false;
            distance=rows.back().distance+length;
            // Both edges must advance. Reject cusps and folds before cooking.
            auto bend=(glm::normalize(across)-rows.back().right)*(.5f*width);
            if (std::abs(glm::dot(step,bend))>=.98f*length*length) return false;
        }
        rows.push_back({p,glm::normalize(across),distance});
        return true;
    };
    auto split=[&](auto&& self,glm::vec3 a,glm::vec3 b,glm::vec3 c,glm::vec3 d,int depth)->bool {
        auto ab=(a+b)*.5f, bc=(b+c)*.5f, cd=(c+d)*.5f;
        auto e=(ab+bc)*.5f, f=(bc+cd)*.5f, mid=(e+f)*.5f;
        // Bound the control polygon against a straight cubic, including S bends.
        if (glm::length(d-a)<=2 && glm::length(b-a-(d-a)/3.f)<.025f &&
            glm::length(c-d+(d-a)/3.f)<.025f)
            return sample(d,d-c);
        return depth<16 && self(self,a,ab,e,mid,depth+1) && self(self,mid,f,cd,d,depth+1);
    };
    if (!sample(points.front(),points[1]-points[0])) return fail("Separate the first two points.");
    for (size_t i=1;i<points.size();++i) {
        auto a=points[i-1],d=points[i];
        auto b=a+(i>1 ? (d-points[i-2])/6.f : (d-a)/3.f);
        auto c=d-(i+1<points.size() ? (points[i+1]-a)/6.f : (d-a)/3.f);
        if (glm::length(d-a)<.25f || !split(split,a,b,c,d,0))
            return fail("Bend too tight, steep or long. Spread points apart or split the route.");
    }
    if (preview) { out=std::move(road); return true; }
    auto strip=[&](MeshData& mesh,float left,float right,int material){
        unsigned first=unsigned(mesh.indices.size());
        for (size_t i=0;i<rows.size();++i) {
            auto& row=rows[i];
            glm::vec3 forward=rows[std::min(i+1,rows.size()-1)].center-rows[i?i-1:0].center;
            auto normal=glm::normalize(glm::cross(row.right,forward));
            unsigned j=unsigned(mesh.vertices.size());
            for(float x:{left,right}) {
                MeshVertex v;
                v.position=row.center+x*row.right;
                v.normal=normal;
                v.tangent=glm::vec4(row.right,1);
                v.uv={(x+width*.5f)/4.f,row.distance/4.f};
                mesh.vertices.push_back(v);
            }
            if(i) mesh.indices.insert(mesh.indices.end(),{j-2,j-1,j,j,j-1,j+1});
        }
        if(material>=0)
            mesh.primitives.emplace_back(first,unsigned(mesh.indices.size())-first,material,
                                         "road-"+std::to_string(mesh.primitives.size()));
    };
    float h=width*.5f;
    strip(road.surface,-h,h,-1);
    for(auto color:{glm::vec3(.075f,.081f,.087f),glm::vec3(.86f,.84f,.72f)}) {
        MaterialDefinition m;
        m.model=MaterialModel::PBR;
        m.baseColor=glm::vec4(color,1);
        m.roughness=.87f;
        road.visual.materials.push_back(m);
    }
    std::array<float,8> bands={-h,-h+.16f,-h+.28f,-.065f,.065f,h-.28f,h-.16f,h};
    for(unsigned i=0;i<7;++i) strip(road.visual,bands[i],bands[i+1],int(i%2));
    out=std::move(road);
    return true;
}
}
