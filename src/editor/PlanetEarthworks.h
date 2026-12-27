#pragma once
#include "PlanetStamp.h"
#include "PlanetWater.h"
#include "SceneFingerprint.h"

// A bounded, world-horizontal construction site. World X/Z are the coordinates
// consumed by the existing road and water planners. Only the provider is edited.
namespace PlanetEarthworks {
constexpr int N=128;
constexpr double half=32;
inline glm::dvec3 Origin(const Scene& scene,const PlanetSettings& s){
    return s.center-scene.Settings().worldOrigin+glm::dvec3(0,s.radius,0);
}
inline bool Grid(const Scene& scene,const PlanetSettings& s,TerrainV2::Source& grid,glm::vec3& pivot,std::string& error){
    auto origin=Origin(scene,s);
    if(s.radius<512 || glm::length(origin)>4096 || s.collisionSpacing>1){
        error="Use a planet radius of at least 512 m, collision spacing up to 1 m and the world-up pole near the scene origin.";
        return false;
    }
    pivot=glm::vec3(origin);
    PlanetSurface surface(s);
    grid=TerrainV2::Create(N+1,N+1,2*half/N);
    const auto inverse=glm::inverse(glm::normalize(s.rotation));
    for(int j=0;j<=N;++j)for(int i=0;i<=N;++i){
        const double x=i*grid.spacing-half,z=j*grid.spacing-half;
        double y=s.radius;
        for(int step=0;step<6;++step){
            const double r=s.radius+surface.HeightAt(inverse*glm::normalize(glm::dvec3(x,y,z)));
            const double next=std::sqrt(r*r-x*x-z*z);
            if(std::abs(next-y)<1e-6){y=next;break;}
            if(step==5){error="Planet surface too steep to sample vertically.";return false;}
            y=next;
        }
        grid.heights[j*(N+1)+i]=float(y-s.radius);
    }
    return true;
}

struct Revision {
    SceneObjectId owner=0,waterTile=0;
    PlanetSettings settings;
    std::map<SceneObjectId,TerrainRevision::Products> products;
    void Install(Scene& scene)const{
        if(!owner)return;
        scene.Find(owner)->planet=settings;
        for(const auto& [id,p]:products)TerrainRevision::Install(scene.Find(id),p);
    }
    bool Prepare(EditorContext& c,const SceneObject& parent,const PlanetSettings& base,
                 const TerrainV2::Source& result,std::string& error,SceneObjectId bed=0,bool checkOnly=false,
                 const PlanetWater::Bounds *water=nullptr){
        const auto& scene=c.document.GetScene();
        if(!parent.planet || parent.prefabRoot || parent.parent || result.samplesX!=N+1 ||
           result.samplesZ!=N+1 || result.spacing!=.5f){
            error="Invalid planetary work area.";return false;
        }
        if(!bed && PlanetStamp::HasBed(c,parent)){
            error="This planet already owns a water bed. Edit that body or undo the water first.";return false;
        }
        TerrainV2::Source dry;
        glm::vec3 pivot;
        if(!Grid(scene,base,dry,pivot,error))return false;
        bool changed=false;
        for(int j=0;j<=N;++j)for(int i=0;i<=N;++i){
            auto k=j*(N+1)+i;
            if(result.heights[k]==dry.heights[k])continue;
            if(std::hypot(i-64.,j-64.)>52){
                error="Keep the entire grade or bed within 26 m of the world-up pole.";return false;
            }
            changed=true;
        }
        if(!changed){error="No planetary terrain samples changed.";return false;}
        // Inverse-project into the exact radial patch basis used by HeightAt.
        // Pad beyond the changed area so its boundary window stays well conditioned.
        const auto q=glm::normalize(base.rotation);
        const auto n=glm::normalize(glm::inverse(q)*glm::dvec3(0,1,0));
        const auto a=glm::normalize(glm::cross(std::abs(n.y)<.8 ? glm::dvec3(0,1,0):glm::dvec3(1,0,0),n));
        const auto b=glm::cross(n,a);
        PlanetHeightPatch patch{n,48,193,{}};
        const PlanetSurface initial(base);
        for(int j=-96;j<=96;++j)for(int i=-96;i<=96;++i){
            const auto d=glm::normalize(n*base.radius+.5*(a*double(i)+b*double(j)));
            const auto up=q*d;
            const auto p=up*(base.radius+initial.HeightAt(d));
            const double x=(p.x+half)*2,z=(p.z+half)*2;
            double delta=0;
            if(x>=0 && z>=0 && x<N && z<N && std::abs(i)<96 && std::abs(j)<96){
                auto k=int(z)*(N+1)+int(x);
                auto diff=[&](int t){return double(result.heights[t])-dry.heights[t];};
                delta=glm::mix(glm::mix(diff(k),diff(k+1),x-int(x)),
                               glm::mix(diff(k+N+1),diff(k+N+2),x-int(x)),z-int(z));
                delta/=up.y*std::pow((1-i*i/9216.)*(1-j*j/9216.),2);
            }
            patch.heights.push_back(delta);
        }
        settings=base;
        settings.patches.push_back(std::move(patch));
        if(!ValidatePlanetSettings(settings,error))return false;
        owner=parent.id;
        std::map<SceneObjectId,TerrainV2::Source> updated;
        if(!PlanetStamp::Rebind(c,parent,PlanetSurface(*parent.planet),settings,updated,error,false,false,true))return false;
        if(water && !water->Covered(settings,scene.Settings().worldOrigin,updated,waterTile,error))return false;
        if(checkOnly)return true;
        for(const auto& [id,s]:updated)
            if(!TerrainRevision::Cook(s,c,products[id],"planet-",error))return false;
        Scene candidate=scene;
        Install(candidate);
        return TerrainV2::ValidatePlanetTerrains(candidate,&c.assets,error);
    }
};
}
