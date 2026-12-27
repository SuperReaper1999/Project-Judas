#pragma once
#include "planet/PlanetGeography.h"
#include "MeshData.h"
#include "terrain/TerrainTopology.h"
#include "road/RoadGeometry.h"
#include <algorithm>
#include <cmath>

// Split the generator's triangles at the same metre lattice in every
// connected piece. Clipped paint, asphalt, collision and differently
// triangulated junctions must agree along an entire edge, not just its ends.
namespace PlanetRoad {
using V=glm::dvec3;
// Deck::bake clips the asphalt around each paint strip. Split the long
// neighbour edges at every resulting T before applying the radial map.
// Both deck materials use the same UV basis. Leave the island and rails
// alone because their hard edges can use different UVs at one position.
inline void ClosePaintEdges(MeshData &mesh) {
    MeshData deck;
    std::vector<uint32_t> rest;
    std::vector<MeshPrimitive> other;
    const auto &source=mesh.vertices;
    for(auto part:mesh.primitives) {
        auto begin=mesh.indices.begin()+part.first;
        if(part.material>1) {
            part.first=unsigned(rest.size());
            rest.insert(rest.end(),begin,begin+part.count);
            other.push_back(part);
            continue;
        }
        part.first=unsigned(deck.indices.size());
        for(auto it=begin;it!=begin+part.count;++it) {
            deck.indices.push_back(unsigned(deck.vertices.size()));
            deck.vertices.push_back(source[*it]);
        }
        deck.primitives.push_back(part);
    }
    TerrainV2::ConformChunkTopology(deck,4.f,1.e-5);
    for(auto &part:other) {
        part.first+=unsigned(deck.indices.size());
        deck.primitives.push_back(part);
    }
    for(auto i:rest) {
        deck.indices.push_back(unsigned(deck.vertices.size()));
        deck.vertices.push_back(source[i]);
    }
    mesh.primitives.swap(deck.primitives);
    mesh.indices.swap(deck.indices);
    mesh.vertices.swap(deck.vertices);
}
inline bool Project(MeshData &mesh,const PlanetFrame &frame,V anchor,bool physical,std::string &error){
    if(!frame.arcRadius)return true;
    const size_t vertexLimit=physical?65536:1000000, indexLimit=physical?196608:3000000;
    // A cell diagonal s*sqrt(2) sags by ~s²/(4R). Keep it below 4 mm.
    const double step=std::min(12.,std::sqrt(frame.arcRadius*.014));
    const V origin=frame.Embed(anchor);
    for(auto &v:mesh.vertices) {
        auto p=V(v.position)+anchor;
        if(!(std::hypot(p.x,p.z)<frame.arcRadius*.25 && std::abs(p.y)<frame.arcRadius*.25)){
            error="Split the route closer to the ground. A single road can span up to a quarter radius from its anchor.";
            return false;
        }
    }
    struct Point {
        V p;
        MeshVertex v;
    };
    auto coord=[](V p,int axis){return axis==4?p.x+p.z:p[axis];};
    auto lerp=[&](Point a, Point b, int axis, double boundary) {
        if(coord(a.p,axis)>coord(b.p,axis))std::swap(a,b);
        double t=(boundary-coord(a.p,axis))/(coord(b.p,axis)-coord(a.p,axis));
        Point r;
        r.p=glm::mix(a.p,b.p,t);
        if(axis==4)r.p.z=boundary-r.p.x;
        else r.p[axis]=boundary;
        r.v.normal=glm::mix(a.v.normal,b.v.normal,float(t));
        r.v.tangent=glm::mix(a.v.tangent,b.v.tangent,float(t));
        r.v.uv=glm::mix(a.v.uv,b.v.uv,float(t));
        r.v.uv1=glm::mix(a.v.uv1,b.v.uv1,float(t));
        return r;
    };
    std::vector<MeshVertex> vertices;
    std::vector<uint32_t> indices;
    auto unit=[](V v){return glm::length(v)>1.e-12?glm::vec3(glm::normalize(v)):glm::vec3(0);};
    auto append=[&](Point p) {
        auto jac=frame.Differential(p.p);
        // Piecewise affine ground, plus the radial offset for bank and
        // raised furniture. Even long edges split differently by the paint
        // clipper follow the same surface as the unmarked drive collider.
        V base=p.p;
        base.y=0;
        auto a=step*glm::floor(base/step);
        auto t=(base-a)/step;
        double sign=1;
        if(t.x+t.z>1){a+=V(step,0,step);t=V(1,0,1)-t;sign=-1;}
        V ground=frame.Embed(a)*(1-t.x-t.z) + frame.Embed(a+V(sign*step,0,0))*t.x +
                 frame.Embed(a+V(0,0,sign*step))*t.z;
        p.v.position=glm::vec3(ground+jac[1]*p.p.y-origin);
        if(!physical){
            p.v.normal=unit(glm::transpose(glm::inverse(jac))*V(p.v.normal));
            p.v.tangent=glm::vec4(unit(jac*V(p.v.tangent)),p.v.tangent.w);
        }
        vertices.push_back(p.v);
    };
    using Face=std::vector<Point>;
    auto split=[&](auto &self,const Face &poly,int axis)->bool{
        if(poly.size()<3)return true;
        for(;axis<=4;axis+=2){
            double a=coord(poly[0].p,axis),b=a;
            for(auto &p:poly){
                a=std::min(a,coord(p.p,axis));
                b=std::max(b,coord(p.p,axis));
            }
            double cut=std::round((a+b)*.5/step)*step;
            if(cut<=a+1.e-8 || cut>=b-1.e-8)continue;
            Face low,high;
            auto *last=&poly.back();
            for(auto &p:poly) {
                double d=coord(p.p,axis)-cut;
                if(d*(coord(last->p,axis)-cut)<0){
                    auto v=lerp(*last,p,axis,cut);
                    low.push_back(v);
                    high.push_back(v);
                }
                if(d<=0)low.push_back(p);
                if(d>=0)high.push_back(p);
                last=&p;
            }
            return self(self,low,axis) && self(self,high,axis);
        }
        if(vertices.size()+poly.size()>vertexLimit || indices.size()+3*(poly.size()-2)>indexLimit) {
            error="This curved road exceeds the mesh cooking budget. Split the route or reduce repeated detail.";
            return false;
        }
        unsigned first=unsigned(vertices.size());
        for(auto &v:poly)append(v);
        for(unsigned j=2;j<poly.size();++j)indices.insert(indices.end(),{first,first+j-1,first+j});
        return true;
    };
    std::vector<unsigned> starts(mesh.indices.size()/3+1);
    for(size_t i=0;i<mesh.indices.size();i+=3){
        starts[i/3]=unsigned(indices.size());
        Face poly;
        for(unsigned j=0;j<3;++j){
            auto &v=mesh.vertices.at(mesh.indices[i+j]);
            poly.push_back({V(v.position)+anchor,v});
        }
        if(!split(split,poly,0))return false;
    }
    starts.back()=unsigned(indices.size());
    for(auto &part:mesh.primitives){
        unsigned first=starts.at(part.first/3);
        part.count=starts.at((part.first+part.count)/3)-first;
        part.first=first;
    }
    mesh.vertices=std::move(vertices);
    mesh.indices=std::move(indices);
    return true;
}

// Test the full swept deck, including banked edges. The waterline and
// foundation boxes have their own local up, irrespective of cube face.
inline bool Crossing(const PlanetSettings &s,const PlanetFrame &frame,const RoadSpline::Bend &bend,
                     glm::vec3 origin,float width,float walk,const PlanetFeature &target,std::string &error){
    using P=glm::dvec2;
    if(glm::dot(frame.axis,target.frame.axis)<.7)return true;
    std::vector<P> boundary(target.footprint.begin(),target.footprint.end());
    if(target.foundation) {
        double x=target.halfExtents.x,z=target.halfExtents.z;
        boundary={{x,-z},{x,z},{-x,z},{-x,-z}};
    }
    if(boundary.empty())return true;
    const auto rel=glm::transpose(target.frame.Basis());
    const auto from=rel*frame.Basis();
    const V shift=rel*(frame.axis*(s.radius+frame.altitude)-target.frame.axis*(s.radius+target.frame.altitude))-V(target.local);
    auto project=[&](glm::vec3 v){return shift+from*frame.Embed(V(v)+V(origin));};
    auto check=[&](std::array<V,3> tri,bool protectedSpan) {
        std::array<P,3> roof;
        for(unsigned i=0;i<3;++i)roof[i]={tri[i].x,tri[i].z};
        auto separated=[&](const auto &poly) {
            P prev=poly.back();
            for(P p:poly) {
                P n{p.y-prev.y,prev.x-p.x};
                prev=p;
                if(glm::dot(n,n)<1.e-20)continue;
                auto range=[&](const auto &points){
                    double lo=INFINITY,hi=-INFINITY;
                    for(P v:points){double k=glm::dot(v,n);lo=std::min(lo,k);hi=std::max(hi,k);}
                    return P(lo,hi);
                };
                auto a=range(roof),b=range(boundary);
                if(a.x>b.y || a.y<b.x)return true;
            }
            return false;
        };
        if(separated(roof) || separated(boundary))return true;
        if(target.foundation) {
            error="The road overlaps a building foundation. Move the route or base before applying.";
            return false;
        }
        if(protectedSpan && std::min({tri[0].y,tri[1].y,tri[2].y})>=.25)return true;
        error="The road crosses water. Mark the span as a bridge and leave at least 25 cm above the waterline.";
        return false;
    };
    if(bend.rows.empty()){
        const auto &m=bend.surface;
        for(size_t i=0;i<m.indices.size();i+=3){
            std::array<V,3> p;
            for(unsigned n=0;n<3;++n)p[n]=project(m.vertices.at(m.indices[i+n]).position);
            if(!check(p,false))return false;
        }
    }
    for(size_t i=1;i<bend.rows.size();++i){
        auto &a=bend.rows[i-1], &b=bend.rows[i];
        auto edge=[&](const auto &row){return row.right*(width*row.scale*.5f+walk);};
        auto l=project(a.center-edge(a)),r=project(a.center+edge(a));
        auto x=project(b.center-edge(b)),y=project(b.center+edge(b));
        if(!check({l,r,x},b.skipGrade) || !check({r,x,y},b.skipGrade))return false;
    }
    return true;
}
} // namespace PlanetRoad
