#include "PlanetConstruction.h"
#include "PlanetStamp.h"
#include "DebugDraw.h"
#include "WorldSketch.h"
#include <algorithm>

namespace PlanetConstruction {
using V=glm::dvec3;
void Space::Ray(glm::vec3 &eye,glm::vec3 &direction) const {
    const auto inverse=glm::transpose(rotation);
    eye=glm::vec3(inverse*(V(eye)-origin));
    direction=glm::vec3(inverse*V(direction));
}
void Space::Overlay(const DebugLineList &local,DebugLineList &world,WorldSketch &sketch) const {
    for(auto &line:local.Lines())world.Line(Point(line.a),Point(line.b),line.color);
    for(auto &face:sketch.faces)for(auto &v:face)v=Point(v);
    for(auto &point:sketch.handles)point=Point(point);
    if(sketch.warning)for(auto &v:sketch.limit)v=Point(v);
}

static bool Fail(std::string &error,const char *why){error=why;return false;}
static PlanetSettings Base(const PlanetSettings &s){return PlanetGeography::GroundOnly(s);}

bool Pick(const PlanetSettings &s,V eye,V ray,PlanetFrame &out,std::string &error){
    // Iterate from the closest visible intersection of the selected sphere,
    // including mountain relief. Ignore prior constructions, checked on Apply.
    PlanetSurface ground(Base(s));
    auto shell=ground.settings;
    V axis;
    for(int i=0;i<12;++i) {
        if(!PlanetStamp::Pick(shell,eye,ray,axis))return Fail(error,"Aim at the planet surface, inside the horizon.");
        double height=ground.HeightAt(axis);
        if(std::abs(s.radius+height-shell.radius)<1e-5) {
            if(glm::dot(ground.Point(axis)-eye,ray)<=0)return Fail(error,"Move above the planet surface.");
            out={axis,height};
            return true;
        }
        shell.radius=s.radius+height;
    }
    return Fail(error,"Aim more directly at the ground on this slope.");
}

bool Grid(const PlanetSettings &s,const PlanetFrame &frame,double extent,TerrainV2::Source &grid,std::string &error){
    if(s.radius<512 || s.collisionSpacing>1 || !frame || !(extent>0 && extent<=128 && extent<=s.radius*.125))
        return Fail(error,"Use a local footprint up to 513 samples across on a planet of at least 512 m radius with collision spacing up to 1 m.");
    auto cells=16u*unsigned(std::ceil(extent/8));
    const auto basis=frame.Basis();
    grid=TerrainV2::Create(2*cells+1,2*cells+1,.5f,32);
    const PlanetSurface surface(Base(s));
    const unsigned n=grid.samplesX;
    for(unsigned j=0;j<n;++j)for(unsigned i=0;i<n;++i){
        const double x=(double(i)-cells)*.5,z=(double(j)-cells)*.5;
        double y=s.radius+frame.altitude;
        for(int step=0;step<8;++step) {
            const double radius=s.radius+surface.HeightAt(basis*V(x,y,z));
            const double next=std::sqrt(radius*radius-x*x-z*z);
            if(std::abs(next-y)<1e-6){y=next;break;}
            if(step==7)return Fail(error,"This slope folds across the construction plane. Use a smaller footprint.");
            y=next;
        }
        grid.heights[j*n+i]=float(y-s.radius-frame.altitude);
    }
    return true;
}

bool Prepare(EditorContext &c,const SceneObject &parent,PlanetFeature feature,const std::string &expected,
             const TerrainV2::Source &shaped,const std::vector<unsigned char> &covered,
             PlanetSettings &result,std::string &error) {
    auto &scene=c.document.GetScene();
    if(!parent.planet || parent.prefabRoot || parent.parent || c.phase!=EditorPanelPhase::Edit ||
       !feature.frame || !feature.id || PlanetStamp::HasBed(c,parent))
        return Fail(error,"Use a scene planet without a legacy final bed for independent construction.");
    const auto &s=*parent.planet;
    if(glm::length(feature.frame.Origin(s,scene.Settings().worldOrigin))>65536)
        return Fail(error,"This location is too far from the scene origin for precise local meshes.");
    if(!covered.empty()) {
        const unsigned n=shaped.samplesX;
        if(n<3 || !(n&1) || shaped.samplesZ!=n || shaped.spacing!=.5f ||
           covered.size()!=size_t(n)*n || covered.size()!=shaped.heights.size())
            return Fail(error,"Invalid planet grade or bed samples.");
        const double half=(n-1)*.25;
        TerrainV2::Source dry;
        if(!Grid(s,feature.frame,half,dry,error))return false;
        double reach=0;
        for(unsigned j=0;j<n;++j)for(unsigned i=0;i<n;++i)if(covered[j*n+i]){
            if(!i || !j || i+1==n || j+1==n)return Fail(error,"The banks or shoulder reach outside the work grid.");
            reach=std::max(reach,std::hypot(i*.5-half,j*.5-half)+1);
        }
        const PlanetSurface base(Base(s));
        const auto inverse=glm::transpose(feature.frame.Basis());
        bool folded=false;
        // Invert the tangent grade on the canonical radial lattice. Interpolate
        // the change, never a replacement for the unedited analytic surface.
        auto sample=[&](V axis,float &output) {
            const auto up=inverse*axis;
            const auto radius=s.radius+base.HeightAt(axis);
            double delta=0;
            for(unsigned iteration=0;iteration<10;++iteration) {
                auto p=up*(radius+delta);
                double x=2*(p.x+half),z=2*(p.z+half);
                if(x<0 || z<0 || x>=n-1 || z>=n-1)return false;
                auto k=unsigned(z)*n+unsigned(x);
                if(!covered[k] && !covered[k+1] && !covered[k+n] && !covered[k+n+1])return false;
                auto at=[&](unsigned i){return double(shaped.heights[i])-dry.heights[i];};
                double d=glm::mix(glm::mix(at(k),at(k+1),x-unsigned(x)),
                                  glm::mix(at(k+n),at(k+n+1),x-unsigned(x)),z-unsigned(z));
                // Account for the displacement along the sloping ray on
                // curved ground. At the dry rim the limit is exactly zero.
                double next=d/up.y;
                if(std::abs(next-delta)<1e-5) {
                    output=float(next);
                    return true;
                }
                delta=next;
            }
            folded=true;
            return false;
        };
        // Provider certificates keep all radial samples above .75 R.
        if(!PlanetGeography::Raster(s,feature,reach*1.4,sample,error))return false;
        if(folded)return Fail(error,"The bed or grade folds over this radius. Reduce the slope or move the work plane.");
    }
    result=s;
    if(!PlanetGeography::Replace(result,std::move(feature),expected,error))return false;
    Scene candidate=scene;
    candidate.Find(parent.id)->planet=result;
    return TerrainV2::ValidatePlanetTerrains(candidate,&c.assets,error);
}
} // namespace PlanetConstruction
