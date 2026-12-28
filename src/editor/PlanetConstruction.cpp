#include "PlanetConstruction.h"
#include "EditorCamera.h"
#include "EditorSceneGeometry.h"
#include "EditorContext.h"
#include "PlanetStamp.h"
#include "RoadSpline.h"
#include "EditorPanels.h"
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
    for(auto &m:sketch.magnets)m.point=Point(m.point);
    if(sketch.warning)for(auto &v:sketch.limit)v=Point(v);
}

bool FrameSite(EditorContext &c,EditorCamera &camera,uint64_t object,bool opening) {
    if(camera.Is2D())return false;
    const auto &scene=c.document.GetScene();
    const SceneObject *owner=nullptr;
    const auto *feature=PlanetGeography::Find(scene,object,owner);
    if(!feature || feature->ocean)return false;
    const Space space(*owner->planet,feature->frame,scene.Settings().worldOrigin);
    auto focus=feature->local;
    float range=std::max(opening ? 64.f : 12.f,3.f*glm::length(feature->halfExtents));
    if(feature->foundation) {
        // A foundation often carries a building much taller than its pad.
        // Use the ordinary box/sphere hints on direct visual attachments.
        for(const auto &child:scene.Objects())
            if(child.parent==object && child.render && child.renderVisible && child.render->visible)
                range=std::max(range,2.4f*(glm::length(child.transform.position)+EditorSceneGeometry::PickRadius(child)));
    }
    if(!feature->mesh.empty()) {
        // A route's transform can be its first control or a shared junction
        // anchor. Use the existing source reader, without opening a draft.
        RoadSpline::Draft road;
        range=std::max(range,34.f);
        if(RoadSpline::Load(road,c,object) && !road.points.empty()) {
            auto lo=road.points.front(),hi=lo;
            for(auto point:road.points) {
                lo=glm::min(lo,point);
                hi=glm::max(hi,point);
            }
            focus=(lo+hi)*.5f;
            range=std::max(range,1.15f*(glm::length(hi-lo)+road.width));
        }
    }
    const auto point=space.Point(focus);
    if(!(glm::length(point)<=65536) || !std::isfinite(range))return false;
    camera.SetSurfaceView(glm::mat3(space.rotation),point,range);
    c.panels.cameraFocus=point;
    return true;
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

bool Grid(const PlanetSettings &s,const PlanetFrame &frame,double extent,TerrainV2::Source &grid,std::string &error,glm::vec3 offset){
    if(s.radius<512 || s.collisionSpacing>1 || !frame || !(extent>0 && extent<=128 && extent<=s.radius*.125))
        return Fail(error,"Use a local footprint up to 513 samples across on a planet of at least 512 m radius with collision spacing up to 1 m.");
    auto cells=16u*unsigned(std::ceil(extent/8));
    const auto basis=frame.Basis();
    grid=TerrainV2::Create(2*cells+1,2*cells+1,.5f,32);
    const PlanetSurface surface(Base(s));
    const unsigned n=grid.samplesX;
    for(unsigned j=0;j<n;++j)for(unsigned i=0;i<n;++i){
        const double x=(double(i)-cells)*.5+offset.x,z=(double(j)-cells)*.5+offset.z;
        if(frame.arcRadius) {
            const auto axis=frame.Embed({x,0,z})+V(0,frame.arcRadius,0);
            grid.heights[j*n+i]=float(surface.HeightAt(basis*axis)-frame.altitude);
            continue;
        }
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
             PlanetSettings &result,std::string &error,glm::vec3 offset) {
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
        if(!Grid(s,feature.frame,half,dry,error,offset))return false;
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
            if(up.y<=0)return false;
            const double arc=feature.frame.arcRadius;
            const auto radius=arc?arc:s.radius+base.HeightAt(axis);
            double delta=0;
            for(unsigned iteration=0;iteration<10;++iteration) {
                auto p=feature.frame.Coordinates(up*(radius+delta)-V(0,arc,0))-V(offset);
                double x=2*(p.x+half),z=2*(p.z+half);
                if(x<0 || z<0 || x>=n-1 || z>=n-1)return false;
                auto k=unsigned(z)*n+unsigned(x);
                if(!covered[k] && !covered[k+1] && !covered[k+n] && !covered[k+n+1])return false;
                auto at=[&](unsigned i){return double(shaped.heights[i])-dry.heights[i];};
                double d=glm::mix(glm::mix(at(k),at(k+1),x-unsigned(x)),
                                  glm::mix(at(k+n),at(k+n+1),x-unsigned(x)),z-unsigned(z));
                // Account for the displacement along the sloping ray on
                // curved ground. At the dry rim the limit is exactly zero.
                if(arc){output=float(d);return true;}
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
        const auto axis=feature.frame.axis;
        if(feature.frame.arcRadius)
            feature.frame.axis=glm::normalize(feature.frame.Basis()*(feature.frame.Embed(offset)+V(0,feature.frame.arcRadius,0)));
        if(!PlanetGeography::Raster(s,feature,reach*1.4,sample,error))return false;
        feature.frame.axis=axis;
        if(folded)return Fail(error,"The bed or grade folds over this radius. Reduce the slope or move the work plane.");
    }
    if(feature.mesh.empty() && !RoadSpline::CheckPlanetRoads(c,s,feature,error))return false;
    result=s;
    if(!PlanetGeography::Replace(result,std::move(feature),expected,error))return false;
    Scene candidate=scene;
    candidate.Find(parent.id)->planet=result;
    return TerrainV2::ValidatePlanetTerrains(candidate,&c.assets,error);
}

bool Foundation(EditorContext &c,uint64_t owner,uint64_t object,const PlanetFrame &frame,glm::vec3 half,
                bool level,std::string &error){
    auto &doc=c.document;
    auto &scene=doc.GetScene();
    auto *root=scene.Find(owner);
    if(!root || !root->planet || doc.EditInProgress() || (object && doc.Selected()!=object) ||
       (!object && doc.Selected()!=owner) || c.panels.session.roadDirty || c.panels.session.waterDirty)
        return Fail(error,"Select the planet or foundation again and finish other edits first.");
    auto *old=PlanetGeography::Find(*root->planet,object);
    if(object && (!old || !old->foundation || !scene.Find(object)))
        return Fail(error,"The foundation has changed. Select it again.");
    if(!(half.x>=.5f && half.z>=.5f && half.x<=50 && half.z<=50) || !std::isfinite(frame.bearing))
        return Fail(error,"Choose a footprint between 1 and 100 metres wide and deep.");
    PlanetFeature base;
    base.id=object?object:scene.NextId();
    base.frame=frame;
    base.foundation=true;
    base.local.y=half.y;
    base.halfExtents=half;
    TerrainV2::Source grid;
    std::vector<unsigned char> mask;
    if(level){
        if(!Grid(*root->planet,frame,5+std::max(half.x,half.z),grid,error))return false;
        mask.resize(grid.heights.size());
        const unsigned n=grid.samplesX;
        for(unsigned z=0;z<n;++z)for(unsigned x=0;x<n;++x){
            glm::vec2 v=glm::abs(glm::vec2(x,z)-float(n/2))*.5f;
            const float d=glm::length(glm::max(v-glm::vec2(half.x,half.z),glm::vec2(0)));
            if(d>=3.5f)continue;
            mask[z*n+x]=1;
            grid.heights[z*n+x]*=glm::smoothstep(.5f,3.5f,d);
        }
    }
    PlanetSettings next;
    if(!Prepare(c,*root,base,old?old->revision:"",grid,mask,next,error))return false;
    doc.BeginEdit();
    root->planet=std::move(next);
    auto &support=object?*scene.Find(object):scene.CreateObject("Building foundation");
    support.transform.position=base.Position(*scene.Find(owner)->planet,scene.Settings().worldOrigin);
    support.transform.rotation=glm::quat(glm::quat_cast(frame.Rotation(*scene.Find(owner)->planet)));
    if(!object){
        support.render.emplace();
        support.render->color={.45f,.41f,.35f};
        support.body.emplace();
    }
    support.render->halfExtents=support.body->halfExtents=half;
    doc.CommitEdit();
    if(!doc.ValidationError().empty()){error=doc.ValidationError();return false;}
    doc.Select(base.id);
    return true;
}
} // namespace PlanetConstruction
