#pragma once
#include "RoadGeometry.h"
#include "terrain/TerrainSource.h"

namespace RoadSpline {
namespace Detail {
// Each height sample affects the cells in a square of half-size spacing.
// The box axes and triangle edge normals give the smallest square centred on
// the sample that intersects the deck. Extra reach supplies the shoulder.
template<class Visit>
bool VisitDeck(const TerrainV2::Source& grid,const MeshData& mesh,glm::vec3 translation,
               double shoulder,size_t& budget,Visit visit,std::string& error){
    const glm::dvec2 half=glm::dvec2(grid.samplesX-1,grid.samplesZ-1)*(.5*grid.spacing);
    const double spacing=grid.spacing;
    auto project=[](glm::dvec3 v){return glm::dvec2(v.x,v.z);};
    auto outward=[](glm::dvec2 edge){
        return glm::dvec2(-edge.y,edge.x)/(std::abs(edge.x)+std::abs(edge.y));
    };
    for(size_t i=0;i<mesh.indices.size();i+=3){
        auto vertex=[&](size_t k){
            return glm::dvec3(mesh.vertices[mesh.indices[i+k]].position)+glm::dvec3(translation);
        };
        const auto a=vertex(0),b=vertex(1),c=vertex(2);
        const auto n=glm::cross(b-a,c-a);
        if(!(n.y>1e-8)){
            error="Cannot grade a folded or vertical deck";
            return false;
        }
        const auto p=project(a),q=project(b),r=project(c);
        const auto lower=glm::min(p,glm::min(q,r)),upper=glm::max(p,glm::max(q,r));
        const auto lo=glm::max(glm::ivec2(0),glm::ivec2(glm::floor((lower+half-shoulder)/spacing))-1);
        const auto hi=glm::min(glm::ivec2(grid.samplesX-1,grid.samplesZ-1),
                              glm::ivec2(glm::ceil((upper+half+shoulder)/spacing))+1);
        const auto pq=outward(q-p),qr=outward(r-q),rp=outward(p-r);
        for(int z=lo.y;z<=hi.y;++z)for(int x=lo.x;x<=hi.x;++x){
            if(!budget--){error="Deck clearance budget exceeded";return false;}
            const auto v=glm::dvec2(x,z)*spacing-half;
            const auto gap=glm::max(lower-v,v-upper);
            const double reach=std::max({gap.x,gap.y,glm::dot(pq,v-p),glm::dot(qr,v-q),glm::dot(rp,v-r)});
            if(reach>spacing+shoulder)continue;
            const double height=a.y-glm::dot(project(n),v-p)/n.y;
            if(!visit(size_t(z)*grid.samplesX+x,height,std::max(0.0,reach-spacing)))return false;
        }
    }
    return true;
}
} // namespace Detail

// Station grading gives the broad shoulder. For a twisting strip, the
// triangles between stations are not coplanar. Bound each incident terrain
// vertex by the deck plane to preserve clearance everywhere in the overlap.
inline bool ClearDeck(TerrainV2::Source& grid,const Bend& bend,glm::vec3 translation,
                      float clearance,std::string& error){
    size_t budget=2000000;
    auto cut=[&](size_t index,double height,double){
        const double limit=height-clearance;
        if(!(limit>grid.bottom)){error="Deck clearance exceeds terrain depth";return false;}
        auto& h=grid.heights[index];
        h=std::min(h,float(limit));
        return true;
    };
    return Detail::VisitDeck(grid,bend.surface,translation,0,budget,cut,error) &&
           Detail::VisitDeck(grid,bend.visual,translation,0,budget,cut,error);
}

// The caller supplies a coplanar junction mesh and a private dense grid.
// Accumulate its contact footprint, then blend each sample once. Use the
// lowest incident triangle height to allow for roundoff in the cooked plane.
inline bool GradePlanarDeck(TerrainV2::Source& grid,const MeshData& deck,glm::vec3 translation,
                            float shoulder,float clearance,std::string& error,
                            std::vector<unsigned char>* footprint=nullptr, std::vector<float>* strengths=nullptr){
    if(deck.indices.empty() || !(shoulder>=0 && shoulder<=20 && clearance>=.02f && clearance<=1)){
        error="Use a planar deck and valid grading dimensions";
        return false;
    }
    const glm::dvec2 half=glm::dvec2(grid.samplesX-1,grid.samplesZ-1)*(.5*grid.spacing);
    const double margin=double(grid.spacing)+shoulder;
    for(const auto& vertex:deck.vertices){
        const auto p=glm::dvec3(vertex.position)+glm::dvec3(translation);
        if(glm::any(glm::greaterThan(glm::abs(glm::dvec2(p.x,p.z))+margin,half))){
            error="Keep the entire road and shoulder inside the selected landscape bounds";
            return false;
        }
    }
    struct Sample { float weight=0, target=0; };
    std::vector<Sample> blend(grid.heights.size());
    auto collect=[&](size_t index,double height,double outside){
        const float weight=outside==0 ? 1.f : 1.f-glm::smoothstep(0.f,shoulder,float(outside));
        if(weight==0)return true;
        const float target=float(height-clearance);
        if(!(target>grid.bottom && target<grid.top)){
            error="Road grade exceeds landscape height limits";
            return false;
        }
        auto& sample=blend[index];
        sample.target=sample.weight==0?target:std::min(sample.target,target);
        sample.weight=std::max(sample.weight,weight);
        return true;
    };
    size_t budget=2000000;
    if(!Detail::VisitDeck(grid,deck,translation,shoulder,budget,collect,error))return false;
    bool changed=false;
    if(footprint)footprint->assign(blend.size(),0);
    if(strengths)strengths->assign(blend.size(),0);
    for(size_t i=0;i<blend.size();++i){
        const auto& sample=blend[i];
        if(footprint && sample.weight>0)(*footprint)[i]=1;
        if(strengths)(*strengths)[i]=sample.weight;
        if(sample.weight==0 || grid.heights[i]==sample.target)continue;
        const float value=glm::mix(grid.heights[i],sample.target,sample.weight);
        changed|=value!=grid.heights[i];
        grid.heights[i]=value;
    }
    // A geographic grade reserves its footprint even on perfectly level ground.
    // An empty/protected footprint and an ordinary no-op tile edit still fail.
    if(!changed && (!footprint || std::find(footprint->begin(),footprint->end(),1)==footprint->end())){
        error="No terrain changes. Check the deck height and clearance.";return false;}
    return true;
}
}
