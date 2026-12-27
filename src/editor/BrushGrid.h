#pragma once
#include "RiverBrush.h"
#include "Scene.h"
#include "fluid/WaterOutline.h"
#include "fluid/GameWaterBudget.h"
#include "planet/PlanetGeography.h"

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
    // Reserve dry columns landward. The polygon above still seeds exactly
    // the original sea and ExchangeSea stays on the original offshore face.
    if(d.runup>0){
        if(d.shape!=Draft::Coastline || d.edge<0 || d.edge>3 || d.runup>100)
            return fail("Choose up to 100 m of run-up room on a coast.");
        const int axis=d.edge<2?1:0;
        if(d.edge%2)lo[axis]-=d.runup;
        else hi[axis]+=d.runup;
    }
    const auto& pond=reaches.front().water;
    auto span=d.geographic ? 2.f*glm::vec2(pond.halfExtents.x,pond.halfExtents.z)/d.cell : (hi-lo)/d.cell;
    if(!(span.x>=2 && span.y>=2 && span.x<=262144 && span.y<=262144))
        return fail("Grid requires at least two cells across each axis within the 262144 cell budget.");
    grid.spacing=d.cell;
    grid.countX=int(std::ceil(span.x));grid.countZ=int(std::ceil(span.y));
    // Extend down by whole layers. Changing the fall must not shift the
    // sampling lattice over the same upstream pool and change its charge.
    const float fall=d.Release()?std::ceil(d.fall/d.cell)*d.cell:0;
    grid.fillHeight=d.depth+fall;
    // Two extra air layers above a coast with run-up space prevent the
    // first crest from clipping at the ordinary one-cell ceiling.
    grid.countY=int(std::ceil(grid.fillHeight/d.cell))+(d.runup>0?3:1);
    if(d.Release()){
        // Keep the complete wettable domain. Only the initial liquid
        // polygon stops at the head pool. No scripted motion or supply.
        RiverRun run(d);
        if(run.metres.size()!=reaches.size()+1 || reaches.empty())
            return fail("Rebuild the headwater banks from one spline.");
        outline.clear();
        std::vector<glm::vec2> returning;
        outline.push_back(point(reaches[0],0));
        returning.push_back(point(reaches[0],3));
        for(size_t i=0;i<reaches.size();++i){
            const float t=run.InitialPart(i);
            if(t<=0)break;
            auto& r=reaches[i];
            outline.push_back(glm::mix(point(r,0),point(r,1),t));
            returning.push_back(glm::mix(point(r,3),point(r,2),t));
            if(t<1)break;
        }
        outline.insert(outline.end(),returning.rbegin(),returning.rend());
    }
    grid.windResponse=d.windResponse;
    grid.density=reaches.front().water.density;
    grid.color=reaches.front().water.color;
    grid.opacity=reaches.front().water.opacity;
    grid.seaEdge=d.shape==Draft::Coastline?d.edge:-1;
    auto size=glm::vec2(grid.countX,grid.countZ)*d.cell;
    // Align the exchanging face exactly with the authored tile boundary.
    if(grid.seaEdge==1)lo.y=hi.y-size.y;
    if(grid.seaEdge==3)lo.x=hi.x-size.x;
    for(auto& p:outline)p-=lo;
    location={lo.x+size.x*.5f,d.level-grid.fillHeight,lo.y+size.y*.5f};
    glm::vec3 gridHalf=grid.HalfExtents();
    auto gridCentre=location+grid.LocalCenter();
    if(d.geographic) {
        const auto *planet=scene.Find(d.terrain);
        if(!planet || !planet->planet || !d.frame || d.shape!=Draft::Lake)
            return fail("Aim at the planet before choosing the grid.");
        const auto &s=*planet->planet;
        const auto rot=d.frame.Rotation(s);
        location=reaches.front().center-glm::vec3(0,d.depth,0);
        for(size_t i=0;i<outline.size();++i)outline[i]=pond.footprint[i]+size*.5f;
        gridCentre=glm::vec3(d.frame.Origin(s,scene.Settings().worldOrigin)+rot*glm::dvec3(location+grid.LocalCenter()));
        const auto m=glm::mat3(rot);
        gridHalf=glm::abs(m[0])*gridHalf.x+glm::abs(m[1])*gridHalf.y+glm::abs(m[2])*gridHalf.z;
    }
    auto count=[](const auto& g){return std::int64_t(g.countX)*g.countY*g.countZ;};
    JudasWater::DomainBudget budget;
    if(!budget.Admit(count(grid),d.geographic,error))return false;
    for(const auto& o:scene.Objects())if(o.id!=d.water && o.fluidVolume){
        const SceneObject *parent=nullptr;
        auto *p=PlanetGeography::Find(scene,o.id,parent);
        if(!budget.Admit(count(*o.fluidVolume),p && p->cell,error))return false;
        if(o.parent)return fail("Check parented grid bounds before adding brush water.");
        auto& f=*o.fluidVolume;
        auto rot=glm::mat3_cast(o.transform.rotation);
        auto bounds=f.HalfExtents()*o.transform.scale;
        auto half=glm::abs(rot[0])*bounds.x+glm::abs(rot[1])*bounds.y+glm::abs(rot[2])*bounds.z;
        auto center=o.transform.position+rot*(f.LocalCenter()*o.transform.scale);
        if(glm::all(glm::lessThan(glm::abs(gridCentre-center),gridHalf+half)))
            return fail("Grid bounds overlap another Advanced domain. Separate the domains.");
    }
    return true;
}
}
