#pragma once
#include "MeshData.h"
#include <algorithm>
#include <array>
#include "RoadProfile.h"
#include <cmath>

// CPU only. Render strips and contact surface share exactly the same stations.
namespace RoadSpline {
struct Station {
    glm::vec3 center, right;
    float distance;
    float scale=1;
    glm::vec3 up{0,1,0};
    bool skipGrade=false;
};
struct Bend {
    std::vector<Station> rows;
    MeshData visual, surface;
    size_t junctionVertices = 0; // Leading flat deck vertices before swept approaches.
};

// A lateral coordinate combines a fraction of the local road width with a
// constant metre offset. Paint and kerbs stay the same size when lanes widen.
struct Edge { float fraction, offset=0, height=0; };
inline bool Sweep(const Profile& p,Bend& road,bool loop,const MeshData* model,std::string& error){
    auto& rows=road.rows;
    auto& mesh=road.visual;
    for(auto color:{glm::vec3(.075f,.081f,.087f),glm::vec3(.86f,.84f,.72f),
                    glm::vec3(.42f,.43f,.44f),glm::vec3(.25f,.15f,.09f)}){
        MaterialDefinition m;
        m.model=MaterialModel::PBR;
        m.baseColor=glm::vec4(color,1);
        m.roughness=.82f;
        mesh.materials.push_back(m);
    }
    auto finish=[&](unsigned first,int slot){
        mesh.primitives.emplace_back(first,unsigned(mesh.indices.size())-first,slot,
                                     "route-"+std::to_string(mesh.primitives.size()));
    };
    auto band=[&](Edge a,Edge b,int slot,bool physical=false){
        auto& target=slot<0?road.surface:mesh;
        unsigned first=unsigned(target.indices.size());
        for(auto& row:rows){
            float width=row.scale*p.width;
            float x=a.fraction*width+a.offset,y=b.fraction*width+b.offset;
            auto across=glm::normalize((y-x)*row.right+(b.height-a.height)*row.up);
            auto normal=glm::cross(across,glm::cross(row.up,row.right));
            unsigned j=unsigned(target.vertices.size());
            for(auto edge:{a,b}){
                float lateral=edge.fraction*width+edge.offset;
                MeshVertex v;
                v.position=row.center+lateral*row.right+edge.height*row.up;
                v.normal=normal;
                v.tangent=glm::vec4(across,1);
                v.uv={(lateral+edge.height)/4,row.distance/4};
                target.vertices.push_back(v);
            }
            if(&row!=&rows.front())target.indices.insert(target.indices.end(),{j-2,j-1,j,j,j-1,j+1});
        }
        if(slot>=0)finish(first,slot);
        if(physical){
            auto& s=road.surface;
            unsigned start=unsigned(s.vertices.size()),base=unsigned(mesh.vertices.size()-2*rows.size());
            s.vertices.insert(s.vertices.end(),mesh.vertices.begin()+base,mesh.vertices.end());
            for(size_t i=first;i<mesh.indices.size();++i)s.indices.push_back(start+(mesh.indices[i]-base));
        }
    };
    Edge left{-.5f},right{.5f};
    band(left,right,-1);
    if(p.kind==Profile::Rail){
        band(left,right,0);
        for(float x:{-.75f,.75f}){
            Edge a{0,x-.035f,.13f},b{0,x+.035f,.13f},c{0,x-.035f,.28f},d{0,x+.035f,.28f};
            band(a,c,2);band(c,d,2);band(d,b,2);
        }
    }else if(p.kind==Profile::Pavement)band(left,right,2);
    else{
        int lanes=p.kind==Profile::Single?1:p.kind==Profile::Highway?4:2;
        Edge start=left;
        for(int i=0;i<=lanes;++i){
            float f=float(i)/lanes-.5f;
            float shift=i==0?Markings::Margin:i==lanes?-Markings::Margin:0;
            Edge a{f,shift-Markings::HalfPaint},b{f,shift+Markings::HalfPaint};
            band(start,a,0);band(a,b,1);start=b;
        }
        band(start,right,0);
    }
    if(p.walk>0){
        Edge a{-.5f,0,p.kerb},b{.5f,0,p.kerb};
        if(p.kerb>0){band(a,left,2,true);band(right,b,2,true);}
        band({-.5f,-p.walk,p.kerb},a,2,true);
        band(b,{.5f,p.walk,p.kerb},2,true);
    }
    if(!model && p.kind!=Profile::Rail)return true;
    float length=rows.back().distance;
    unsigned count=unsigned(std::ceil(length/p.spacing));
    size_t vertices=model?model->vertices.size():24,indices=model?model->indices.size():36;
    if(!count || !vertices || !indices || count>8192 || vertices>500000/count || indices>1500000/count){
        error="Repeated model budget exceeded or empty mesh. Increase spacing or split the route.";
        return false;
    }
    unsigned first=unsigned(mesh.indices.size());
    size_t j=1;
    for(unsigned i=0;i<count;++i){
        float distance=loop?length*i/count:i*p.spacing;
        while(j+1<rows.size() && rows[j].distance<distance)++j;
        auto& a=rows[j-1];auto& b=rows[j];
        float t=(distance-a.distance)/(b.distance-a.distance);
        auto x=glm::normalize(glm::mix(a.right,b.right,t));
        auto z=glm::normalize(glm::cross(x,glm::mix(a.up,b.up,t)));
        glm::mat3 basis(x,glm::cross(z,x),z);
        auto center=glm::mix(a.center,b.center,t)+p.offset*x;
        if(model){
            unsigned base=unsigned(mesh.vertices.size());
            for(auto v:model->vertices){
                v.position=center+basis*v.position;
                v.normal=basis*v.normal;
                v.tangent=glm::vec4(basis*glm::vec3(v.tangent),v.tangent.w);
                mesh.vertices.push_back(v);
            }
            for(auto k:model->indices)mesh.indices.push_back(base+k);
        }else{
            glm::vec3 half(1.25f,.065f,.11f);
            for(int axis=0;axis<3;++axis)for(float sign:{-1.f,1.f}){
                auto normal=basis[axis]*sign,u=basis[(axis+1)%3],v=glm::cross(normal,u);
                unsigned base=unsigned(mesh.vertices.size());
                for(int k=0;k<4;++k){
                    MeshVertex q;
                    q.normal=normal;q.tangent=glm::vec4(u,1);
                    q.uv={float(k&1),float(k>>1)};
                    q.position=center+basis[1]*half.y+normal*half[axis]+
                        (2*q.uv.x-1)*u*half[(axis+1)%3]+(2*q.uv.y-1)*v*half[(axis+2)%3];
                    mesh.vertices.push_back(q);
                }
                mesh.indices.insert(mesh.indices.end(),{base,base+1,base+2,base+2,base+1,base+3});
            }
        }
    }
    finish(first,3);
    return true;
}

inline bool Generate(const std::vector<glm::vec3>& points, float width, Bend& out, std::string& error, bool preview=false,
                     const Profile* profile=nullptr, bool loop=false,
                     const std::vector<Section>& keys={}, const MeshData* model=nullptr) {
    auto fail = [&](const char* why) { error = why; return false; };
    if(profile && (profile->kind<0 || profile->kind>4 || !(profile->walk>=0 && profile->walk<=6 &&
        profile->kerb>=0 && profile->kerb<=.4f && profile->spacing>=.25f && profile->spacing<=100 &&
        std::abs(profile->offset)<=25)))return fail("Invalid road profile.");
    if(!keys.empty() && keys.size()!=points.size())return fail("Missing road sections.");
    for(auto k:keys) if(!(k.scale>=.5f && k.scale<=2 && std::abs(k.bank)<=35))return fail("Invalid road section.");
    if (points.size()<(loop?3:2) || points.size()>256 || !(width>=(profile?2:4) && width<=(profile?32:16)))
        return fail("Check width and point count (3 required for loops).");
    for (auto p:points)
        if (!(glm::length(p)<100000)) return fail("Point outside the local authoring range.");
    if(profile){
        for(auto key:keys){
            float w=width*key.scale;
            if((profile->kind==Profile::Highway && w<8) || (profile->kind==Profile::Rail && w<2.5f))
                return fail("Widen the highway to 8 m or the rail bed to 2.5 m at every point.");
        }
    }
    Bend road;
    auto& rows=road.rows;
    size_t segment=0;
    auto sample=[&](glm::vec3 p, glm::vec3 tangent,float t) {
        auto across=glm::cross(tangent,glm::vec3(0,1,0));
        if (glm::length(across)<.001f || rows.size()>=4096) return false;
        auto right=glm::normalize(across);
        auto up=glm::normalize(glm::cross(right,tangent));
        float scale=1;
        if(!keys.empty()){
            auto a=keys[segment],b=keys[(segment+1)%keys.size()];
            scale=glm::mix(a.scale,b.scale,t);
            float angle=glm::radians(glm::mix(a.bank,b.bank,t));
            right=right*std::cos(angle)+up*std::sin(angle);
            up=glm::normalize(glm::cross(right,tangent));
        }
        float distance=0;
        if (!rows.empty()) {
            auto step=p-rows.back().center;
            float length=glm::length(step);
            if (length<.001f || std::abs(step.y)>.5f*length) return false;
            distance=rows.back().distance+length;
            // Both edges must advance. Reject cusps and folds before cooking.
            float side=profile?profile->walk:0;
            auto bend=right*(scale*.5f*width+side)-rows.back().right*(rows.back().scale*.5f*width+side);
            if (std::abs(glm::dot(step,bend))>=.98f*length*length) return false;
        }
        rows.push_back({p,right,distance,scale,up,!keys.empty() && keys[segment].bridge});
        return true;
    };
    auto split=[&](auto&& self,glm::vec3 a,glm::vec3 b,glm::vec3 c,glm::vec3 d,int depth,float lo,float hi)->bool {
        auto ab=(a+b)*.5f, bc=(b+c)*.5f, cd=(c+d)*.5f;
        auto e=(ab+bc)*.5f, f=(bc+cd)*.5f, mid=(e+f)*.5f;
        // Bound the control polygon against a straight cubic, including S bends.
        if (glm::length(d-a)<=2 && glm::length(b-a-(d-a)/3.f)<.025f &&
            glm::length(c-d+(d-a)/3.f)<.025f)
            return sample(d,d-c,hi);
        return depth<16 && self(self,a,ab,e,mid,depth+1,lo,(lo+hi)/2) && self(self,mid,f,cd,d,depth+1,(lo+hi)/2,hi);
    };
    if (!sample(points.front(),points[1]-(loop?points.back():points[0]),0)) return fail("Separate the first two points.");
    for (size_t i=1;i<points.size()+loop;++i) {
        segment=i-1;
        auto a=points[i-1],d=points[i%points.size()];
        auto b=a+(i>1 ? (d-points[i-2])/6.f : loop?(d-points.back())/6.f:(d-a)/3.f);
        auto c=d-(i+1<points.size() ? (points[i+1]-a)/6.f : loop?(points[(i+1)%points.size()]-a)/6.f:(d-a)/3.f);
        if (glm::length(d-a)<.25f || !split(split,a,b,c,d,0,0,1))
            return fail("Bend too tight, steep or long. Spread points apart or split the route.");
    }
    if(loop){
        float length=rows.back().distance;
        rows.back()=rows.front();
        rows.back().skipGrade=!keys.empty() && keys.back().bridge;
        rows.back().distance=length;
    }
    if(profile && !preview && !Sweep(*profile,road,loop,model,error))return false;
    if (preview || profile) { out=std::move(road); return true; }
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
