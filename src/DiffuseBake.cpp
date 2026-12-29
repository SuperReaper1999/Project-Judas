// Offline, single-point, first diffuse bounce from selected static PBR boxes.
#include "AssetDatabase.h"
#include "Scene.h"
#include "SceneFingerprint.h"
#include "DiffuseBake.h"

#include <algorithm>
#include <iomanip>
#include <locale>
#include <sstream>
#include <set>
#include <stdexcept>

namespace {
using Vec = glm::dvec3;
constexpr int samples = 4096;
constexpr double pi = 3.141592653589793;
struct Box { Vec low, high, albedo; };

void require(bool ok, const std::string& why) {
    if (!ok) throw std::runtime_error(why);
}

const SceneObject& source(const Scene& scene, SceneObjectId id) {
    auto* o=scene.Find(id);
    require(o,"Missing object #"+std::to_string(id)+". Choose another source.");
    require(!o->parent && !o->socket && !o->animation && o->scripts.empty() &&
            (!o->body || o->body->motion==SceneBodyMotion::Static),
            "Use a static root without scripts or animation: "+o->name);
    return *o;
}

Box wall(const SceneObject& o, const AssetDatabase& db) {
    const auto& t=o.transform;
    require(o.renderVisible && o.render && o.render->visible && o.render->shape==SceneShape::Box &&
            t.rotation==glm::quat(1,0,0,0) && t.scale==glm::vec3(1),
            "need visible axis-aligned unit-scale box: "+o.name);
    const auto& r=*o.render;
    const auto slot=ResolveRenderMaterial(r,0,"");
    const auto* asset=db.Find(slot.asset);
    require(asset && !asset->missing && asset->type==AssetType::Material,
            "need registered material: "+o.name);
    MaterialDefinition m;
    std::string error;
    if (!LoadMaterial(asset->path,m,error)) throw std::runtime_error(error);
    ResolveMaterialWetness(m);
    m=ApplyMaterialOverride(m,slot.overrides);
    require(m.model==MaterialModel::PBR && m.alpha==MaterialAlpha::Opaque &&
            r.alpha==1 && r.textureAsset.empty() && !r.textureCamera &&
            std::all_of(m.maps.begin(),m.maps.end(),[](const auto& map){return map.asset.empty();}),
            "need untextured opaque PBR: "+o.name);
    Vec base=Vec(m.baseColor)*Vec(r.color);
    Vec centre(t.position), half(r.halfExtents);
    for(int i=0;i<3;++i)
        require(base[i]>=0 && base[i]<=1 && half[i]>=.001 && half[i]<=10000 &&
                std::abs(centre[i])<=1e6,"invalid box or reflectance: "+o.name);
    return {centre-half,centre+half,base*(1.-m.metallic)*.96};
}

// Slab test from outside the box. Return only the nearest front face.
bool hit(const Box& b, Vec origin, Vec direction, double& limit, Vec& normal) {
    double start=0, stop=limit;
    Vec face(0);
    for(int i=0;i<3;++i){
        if(std::abs(direction[i])<1e-12){
            if(origin[i]<b.low[i] || origin[i]>b.high[i]) return false;
            continue;
        }
        double a=(b.low[i]-origin[i])/direction[i], z=(b.high[i]-origin[i])/direction[i];
        if(a>z) std::swap(a,z);
        if(a>start){
            start=a;
            face=Vec(0);
            face[i]=direction[i]>0 ? -1 : 1;
        }
        stop=std::min(stop,z);
        if(stop<=start) return false;
    }
    if(start<=0) return false;
    limit=start;
    normal=face;
    return true;
}

void bake(DiffuseProbe& probe, const SceneObject& lamp, const std::vector<Box>& boxes) {
    const Vec origin(probe.centre), light(lamp.transform.position);
    const auto& l=*lamp.light;
    std::array<Vec,6> sums;
    sums.fill(Vec(0));
    for(int k=0;k<samples;++k){
        // Equal solid angle Fibonacci sphere. Misses contribute zero, including sky.
        double y=1.-2.*(k+.5)/samples, radius=std::sqrt(1.-y*y), angle=k*2.399963229728653;
        Vec ray(radius*std::cos(angle),y,radius*std::sin(angle));
        const Box* nearest=nullptr;
        Vec normal(0);
        double distance=1e9;
        for(const auto& b:boxes) if(hit(b,origin,ray,distance,normal)) nearest=&b;
        if(!nearest) continue;
        Vec point=origin+distance*ray, to=light-point;
        double d=glm::length(to);
        if(d>=l.range || d<1e-6) continue;
        Vec wi=to/d;
        double cosine=glm::dot(normal,wi);
        if(cosine<=0) continue;
        Vec unused;
        double limit=d;
        if(std::any_of(boxes.begin(),boxes.end(),[&](const Box& b){
            return &b!=nearest && hit(b,point,wi,limit,unused);
        })) continue;
        // Match ShaderLibrary's point attenuation. Lambert wall radiance,
        // then integrate receiver cosine times dOmega/pi = 4/N.
        double f=d/l.range, w=1.-f*f*f*f;
        Vec radiance=nearest->albedo*Vec(l.color)*(l.intensity*cosine*w*w/((1.+d*d)*pi));
        for(int i=0;i<3;++i)
            sums[i+(ray[i]<0 ? 3 : 0)]+=radiance*(std::abs(ray[i])*4./samples);
    }
    for(int i=0;i<6;++i) probe.faces[i]=glm::vec3(sums[i]);
    require(probe.Valid(),"baked radiance out of range");
}
}


bool EvaluateDiffuseBake(const Scene& scene, const AssetDatabase& db, const DiffuseBakeSetup& setup,
                         DiffuseProbe* result, std::string& signature, std::string& error) try {
    error.clear();
    signature.clear();
    require(scene.Settings().linearRendering,"Enable Linear HDR world rendering.");
    require(db.Problems().empty(),"Repair asset database problems before baking.");
    require(setup.lamp,"Choose a point light.");
    require(!setup.boxes.empty() && setup.boxes.size()<=32,"Choose 1 to 32 wall or blocker boxes.");
    DiffuseProbe probe;
    probe.centre=setup.centre;
    probe.halfSize=setup.halfSize;
    probe.fade=setup.fade;
    require(probe.Valid(),"Invalid centre, half sizes or fade.");
    const auto& lamp=source(scene,setup.lamp);
    require(lamp.light && lamp.light->enabled && lamp.light->kind==SceneLightKind::Point &&
            lamp.light->range>0,"Choose an enabled point light.");
    std::set<SceneObjectId> ids;
    std::vector<Box> boxes;
    for(auto id:setup.boxes){
        require(ids.insert(id).second,"Duplicate box ID.");
        boxes.push_back(wall(source(scene,id),db));
    }
    const Vec origin(probe.centre), light(lamp.transform.position);
    for(const auto& b:boxes)
        for(Vec p:{origin,light})
            require(glm::any(glm::lessThan(p,b.low)) || glm::any(glm::greaterThan(p,b.high)),
                    "probe or lamp inside a selected box");

    // Hash resolved numeric inputs, including material factors from disk. The
    // output is included to catch a mismatched or externally edited probe.
    std::ostringstream key;
    key.imbue(std::locale::classic());
    key<<std::setprecision(17)<<"DiffuseBake/1 ";
    auto vector=[&](Vec v){key<<v.x<<' '<<v.y<<' '<<v.z<<' ';};
    vector(origin); vector(probe.halfSize);
    key<<probe.fade<<' '<<lamp.id<<' ';
    vector(light); vector(lamp.light->color);
    key<<lamp.light->range<<' '<<lamp.light->intensity<<' ';
    for(size_t i=0;i<boxes.size();++i){
        key<<setup.boxes[i]<<' ';
        vector(boxes[i].low); vector(boxes[i].high); vector(boxes[i].albedo);
    }
    if(result) bake(probe,lamp,boxes);
    const auto& current=scene.Settings().diffuseProbe;
    const DiffuseProbe* applied=result ? &probe : (current ? &*current : nullptr);
    if(applied){
        vector(applied->centre); vector(applied->halfSize); key<<applied->fade<<' ';
        for(auto rgb:applied->faces) vector(rgb);
    }
    signature=SceneFingerprintSha256(key.str());
    if(result) *result=probe;
    return true;
} catch(const std::exception& e) {
    error=e.what();
    return false;
}
