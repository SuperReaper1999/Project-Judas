#pragma once
#include "RiverBrush.h"
#include "Scene.h"
#include "fluid/WaterOutline.h"

namespace LakeBrush {
// Derive one domain from the same ordered banks used to carve the landscape.
// The grid origin is its lower corner; the scene owner sits at bottom centre.
inline bool BuildGrid(const Draft& d,const std::vector<Reach>& reaches,const Scene& scene,
                      SceneFluidVolumeComponent& grid,glm::vec3& location,std::string& error){
    auto fail=[&](const char* reason){error=reason;return false;};
    if(reaches.empty() || !(d.cell>=.05f && d.cell<=10 && d.cell<=d.depth && d.cell<=d.bank))
        return fail("Choose cells of 0.05–10 m no larger than depth or bank width.");
    auto point=[](const Reach& r,size_t i){
        return glm::vec2(r.center.x,r.center.z)+r.water.footprint[i];
    };
    auto& outline=grid.fillOutline;
    outline.clear();
    if(d.confluence){
        if(!JoinedOutline(reaches,outline) || JudasWater::PreviewPatches(outline).empty())
            return fail("The branch banks must form one closed, connected outline.");
    }else if(d.shape==Draft::Lake){
        for(size_t i=0;i<reaches.front().water.footprint.size();++i)outline.push_back(point(reaches.front(),i));
    }else{
        for(auto& r:reaches)outline.push_back(point(r,0));
        outline.push_back(point(reaches.back(),1));
        outline.push_back(point(reaches.back(),2));
        for(auto r=reaches.rbegin();r!=reaches.rend();++r)outline.push_back(point(*r,3));
    }
    auto lo=outline.front(),hi=lo;
    for(auto p:outline){lo=glm::min(lo,p);hi=glm::max(hi,p);}
    auto span=(hi-lo)/d.cell;
    if(!(span.x>=2 && span.y>=2 && span.x<=262144 && span.y<=262144))
        return fail("Grid requires at least two cells across each axis within the 262144 cell budget.");
    grid.spacing=d.cell;
    grid.countX=int(std::ceil(span.x));grid.countZ=int(std::ceil(span.y));
    grid.countY=int(std::ceil(d.depth/d.cell))+1;
    grid.fillHeight=d.depth;
    grid.density=reaches.front().water.density;
    grid.color=reaches.front().water.color;
    grid.opacity=reaches.front().water.opacity;
    grid.seaEdge=d.shape==Draft::Coastline?d.edge:-1;
    auto size=glm::vec2(grid.countX,grid.countZ)*d.cell;
    // Align the exchanging face exactly with the authored tile boundary.
    if(grid.seaEdge==1)lo.y=hi.y-size.y;
    if(grid.seaEdge==3)lo.x=hi.x-size.x;
    for(auto& p:outline)p-=lo;
    location={lo.x+size.x*.5f,d.level-d.depth,lo.y+size.y*.5f};
    auto count=[](const auto& g){return std::int64_t(g.countX)*g.countY*g.countZ;};
    auto total=count(grid);
    unsigned regions=1;
    for(const auto& o:scene.Objects())if(o.id!=d.water && o.fluidVolume){
        total+=count(*o.fluidVolume);
        if(++regions>8)return fail("Advanced Water supports up to eight active grids per scene.");
        if(o.parent)return fail("Check parented grid bounds before adding brush water.");
        auto& f=*o.fluidVolume;
        auto rot=glm::mat3_cast(o.transform.rotation);
        auto bounds=f.HalfExtents()*o.transform.scale;
        auto half=glm::abs(rot[0])*bounds.x+glm::abs(rot[1])*bounds.y+glm::abs(rot[2])*bounds.z;
        auto center=o.transform.position+rot*(f.LocalCenter()*o.transform.scale);
        if(glm::all(glm::lessThan(glm::abs(location+grid.LocalCenter()-center),grid.HalfExtents()+half)))
            return fail("Grid bounds overlap another Advanced domain. Separate the domains.");
    }
    if(total>262144){
        error="Scene needs "+std::to_string(total)+" / 262144 cells. Increase cell size or reduce the footprint.";
        return false;
    }
    return true;
}
}
