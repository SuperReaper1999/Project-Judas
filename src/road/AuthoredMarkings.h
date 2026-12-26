#pragma once

#include "RoadMarkings.h"

// Cooked junctions predate the runtime paint profile. They already contain
// metre-scaled coordinates in the junction plane, including every clipped
// paint triangle. Keep the asset, collision and material slots untouched.
namespace RoadSpline::Markings {
inline bool StockFinish(const MaterialDefinition &m, unsigned part) {
    const glm::vec4 colours[]={{.075f,.081f,.087f,1},{.86f,.84f,.72f,1},{.42f,.43f,.44f,1}};
    return part<3 && m.model==MaterialModel::PBR && m.alpha==MaterialAlpha::Opaque &&
           m.baseColor==colours[part] && m.roughness==.82f && !m.metallic && !m.doubleSided &&
           m.emissive==glm::vec3(0) && !m.wetness && m.relief==MaterialDefinition::Relief::Off &&
           std::all_of(m.maps.begin(),m.maps.end(),[](auto &m){return m.asset.empty() &&
                m.encodedImage.empty() && !m.embedded.HasImage();});
}

// Measure radius normal to the actual polygon chord. The 24 sectors of
// each quarter subdivide the mouth and the free outer bank differently.
inline glm::vec2 ChordNormal(glm::vec2 mid, float &scale) {
    const float quarter=1.57079632679f;
    const float angle=std::atan2(.5f,1.6f);
    const float t=std::atan2(std::abs(mid.y),std::abs(mid.x));
    const bool first=t<angle, last=t>=quarter-angle;
    const float start=first?0:last?quarter-angle:angle;
    const float step=first||last?angle/5:(quarter-2*angle)/14;
    const float a=start+(std::floor((t-start)/step)+.5f)*step;
    scale=std::cos(.5f*step);
    return {std::copysign(std::cos(a),mid.x),std::copysign(std::sin(a),mid.y)};
}

inline bool FilteredJunction(const MeshData &src,MeshData &out) {
    const auto &parts=src.primitives;
    if((parts.size()!=2 && parts.size()!=3) || parts[0].part!="junction-0" ||
        parts[1].part!="junction-1" || src.skeletal || src.lods.size()>1 ||
        src.indices.empty() || src.indices.size()>16384 || src.materials.size()<parts.size())return false;
    const bool circle=parts.size()==3;
    if(circle && parts[2].part!="junction-2")return false;
    size_t end=0;
    for(unsigned i=0;i<parts.size();++i){
        if(parts[i].first!=end || !parts[i].count || parts[i].count%3 || parts[i].material!=int(i) ||
           !StockFinish(src.materials[i],i))return false;
        end+=parts[i].count;
    }
    if(end!=src.indices.size())return false;
    for(auto i:src.indices)if(i>=src.vertices.size())return false;
    const unsigned deck=parts[1].first+parts[1].count;
    auto point=[&](unsigned i){return src.vertices[src.indices[i]].uv*4.f;};
    glm::vec2 lo=point(0),hi=lo;
    for(unsigned i=0;i<deck;++i){
        const auto p=point(i);
        if(!std::isfinite(p.x)||!std::isfinite(p.y))return false;
        lo=glm::min(lo,p);hi=glm::max(hi,p);
    }
    // Recognise only T, four-arm and roundabout decks, never forks or a
    // turnout. Validate both ends and the stock paint mask before opting in.
    const float span=hi.y;
    if(span<5 || span>250.01f || std::abs(hi.y+lo.y)>.001f || std::abs(hi.x-span)>.001f)return false;
    float h=0;
    for(unsigned i=0;i<deck;++i)if(std::abs(point(i).y-span)<.001f)h=std::max(h,std::abs(point(i).x));
    const float w=2*h;
    const bool cross=std::abs(lo.x+span)<.001f;
    if(w<4.999f || w>12.001f || (circle && !cross) || (!cross && std::abs(lo.x+h)>.001f))return false;
    const float edge=h-Margin,throat=circle?1.6f*w:h;
    const float ring=1.05f*(throat-w);
    MeshData m;
    m.vertices.reserve(src.indices.size());
    m.indices.reserve(src.indices.size());
    for(unsigned i=0;i<src.indices.size();i+=3){
        Strip strip=Strip::Plain;
        glm::vec2 normal(0);
        float origin=0;
        if(i<deck){
            const auto mid=(point(i)+point(i+1)+point(i+2))/3.f;
            const float side=cross?std::abs(mid.x):mid.x;
            const float along=std::max(side,std::abs(mid.y));
            if(circle && (along<throat || std::min(side,std::abs(mid.y))>h)){
                float scale;
                normal=ChordNormal(mid,scale);
                origin=ring*scale+edge;
                strip=Strip::FarEdge;
            }else{
                normal=side>throat?glm::vec2(0,1):glm::vec2(1,0);
                strip=along<h?(cross?Strip::Plain:Strip::FarEdge):along<throat+MouthGap?Strip::Edges:Strip::Lanes;
            }
            const float x=glm::dot(normal,mid)-origin;
            float dist=strip==Strip::Plain?w:strip==Strip::FarEdge?std::abs(x+edge):std::abs(std::abs(x)-edge);
            if(strip==Strip::Lanes)dist=std::min(dist,std::abs(x));
            const bool painted=i>=parts[1].first;
            // Independent chord ends on the island can leave narrow
            // asphalt wedges. Join them with the continuous profile.
            if(painted && dist>HalfPaint+.001f)return false;
            if(!painted && dist<HalfPaint-.001f && !(circle && strip==Strip::FarEdge))return false;
        }
        for(unsigned j=i;j<i+3;++j){
            auto v=src.vertices[src.indices[j]];
            if(i<deck)v.uv={U(strip,glm::dot(normal,point(j))-origin,w),.5f};
            m.indices.push_back(j);
            m.vertices.push_back(v);
        }
    }
    m.primitives.emplace_back(0,deck,0,"road-deck");
    m.materials.emplace_back();
    m.materials[0].roughness=.82f;
    m.materials[0].maps[0].embedded=ProfileImage(w,glm::vec3(src.materials[0].baseColor),
                                                   glm::vec3(src.materials[1].baseColor),true);
    if(circle){
        m.primitives.emplace_back(deck,parts[2].count,1,parts[2].part);
        m.materials.push_back(src.materials[2]);
    }
    out=std::move(m);
    return true;
}
} // namespace RoadSpline::Markings
