#include "BasicWater.h"
#include "AuthoringJSON.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace {
bool Finite(glm::vec3 v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
bool Inside(const BasicWaterInstance& w, glm::vec3 point) {
    if(w.oceanRadius>0) {
        const double h=glm::length(glm::dvec3(point)-w.oceanCenter)-w.oceanRadius;
        return h<=0 && h>=-w.settings.halfExtents.y;
    }
    const auto p = glm::inverse(w.rotation) * (point - w.position);
    const auto h = w.settings.halfExtents;
    // Adjacent reaches store their common edge relative to different origins.
    // Include roundoff at the seam without expanding legacy boxes.
    if(!w.settings.footprint.empty()){
        const float tolerance=8*std::numeric_limits<float>::epsilon()*std::max({1.f,h.x,h.z});
        for(size_t i=0;i<w.settings.footprint.size();++i)
            if(glm::dot(w.settings.EdgePlane(i),glm::vec3(p.x,p.z,1)) < -tolerance)return false;
        return p.y<=0 && p.y>=-h.y;
    }
    return std::abs(p.x) <= h.x && p.y <= 0 && p.y >= -h.y && std::abs(p.z) <= h.z;
}
}
glm::dmat3 BasicWaterInstance::SeaFrame(glm::dvec3 eye,glm::dvec3 &surface) const {
    const auto away=eye-oceanCenter;
    const auto up=glm::length(away)>1e-9?glm::normalize(away):glm::dvec3(0,1,0);
    const auto seed=std::abs(up.z)<.9?glm::dvec3(0,0,1):glm::dvec3(0,1,0);
    const auto x=glm::normalize(glm::cross(up,seed));
    surface=oceanCenter+up*oceanRadius;
    return {x,up,glm::cross(x,up)};
}

bool ValidateBasicWater(const BasicWaterSettings& s, std::string& error) {
    if (!Finite(s.halfExtents) || glm::any(glm::lessThan(s.halfExtents, glm::vec3(.01f))) ||
        glm::any(glm::greaterThan(s.halfExtents, glm::vec3(100000))) ||
        !Finite(s.color) || glm::any(glm::lessThan(s.color, glm::vec3(0))) ||
        glm::any(glm::greaterThan(s.color, glm::vec3(1))) || !Finite(s.flow) ||
        glm::length(s.flow) > 100 || !std::isfinite(s.waveAmplitude) ||
        s.waveAmplitude < 0 || s.waveAmplitude > std::min(5.f, s.halfExtents.y) ||
        !std::isfinite(s.wavelength) || s.wavelength < .1f || s.wavelength > 10000 ||
        !std::isfinite(s.waveSpeed) || std::abs(s.waveSpeed) > 20 ||
        !std::isfinite(s.opacity) || s.opacity < 0 || s.opacity > 1 ||
        !std::isfinite(s.density) || s.density <= 0 || s.density > 10000) {
        error = "basic water: invalid dimensions, waves, colour, flow or density";
        return false;
    }
    const auto& points=s.footprint;
    if(!(s.blendDistance>=0 && s.blendDistance<=200) ||
       (s.blendDistance>0 && (points.size()!=4 || !Finite(s.mouthFlow) || glm::length(s.mouthFlow)>100))){
        error="Invalid inlet current transition";return false;
    }
    if(!points.empty() && (points.size()<3 || points.size()>16)){
        error="basic water requires 3 to 16 shoreline points";return false;
    }
    for(size_t i=0;i<points.size();++i){
        auto v=points[i];
        if(!(std::abs(v.x)<=s.halfExtents.x && std::abs(v.y)<=s.halfExtents.z &&
             glm::distance(v,points[(i+1)%points.size()])>.01f)){
            error="Invalid water edge or extents";return false;
        }
        auto plane=s.EdgePlane(i);
        for(size_t j=0;j<points.size();++j)
            if(j!=i && j!=(i+1)%points.size() && glm::dot(plane,glm::vec3(points[j],1))<.001f){
                error="Draw one convex lake, without crossing or collinear edges.";return false;
            }
    }
    error.clear(); return true;
}
std::string EncodeBasicWater(const BasicWaterSettings& s) {
    AuthoringJSON::J result={{"version",1},{"enabled",s.enabled},
        {"halfExtents",{s.halfExtents.x,s.halfExtents.y,s.halfExtents.z}},
        {"color",{s.color.x,s.color.y,s.color.z}}, {"flow",{s.flow.x,s.flow.y,s.flow.z}},
        {"waveAmplitude",s.waveAmplitude},{"wavelength",s.wavelength},
        {"waveSpeed",s.waveSpeed},{"opacity",s.opacity},{"density",s.density}};
    if(!s.footprint.empty()){
        result["version"]=2;
        for(auto p:s.footprint)result["footprint"].push_back({p.x,p.y});
    }
    if(s.blendDistance>0){
        result["version"]=3;
        result["mouthFlow"]={s.mouthFlow.x,s.mouthFlow.y,s.mouthFlow.z};
        result["blendDistance"]=s.blendDistance;
    }
    return result.dump();
}
bool DecodeBasicWater(const std::string& text, BasicWaterSettings& out, std::string& error) {
    try {
        if (text.size()>4096) throw std::runtime_error("basic water exceeds text budget");
        auto j=AuthoringJSON::J::parse(text); BasicWaterSettings s;
        const auto schema=AuthoringJSON::J::parse(EncodeBasicWater(s));
        if (!j.is_object()) throw std::runtime_error("basic water requires an object");
        const bool inlet=j.at("version")==3;
        if(inlet){
            if(!j.contains("mouthFlow") || !j.at("blendDistance").is_number() ||
               !((s.blendDistance=j.at("blendDistance").get<float>())>0))
                throw std::runtime_error("invalid inlet current");
        }
        for (auto it=j.begin();it!=j.end();++it)
            if (!(inlet && (it.key()=="mouthFlow" || it.key()=="blendDistance")) && it.key()!="footprint" && !schema.contains(it.key())) throw std::runtime_error("unknown basic water key: "+it.key());
        if(j.contains("footprint")){
            auto& points=j["footprint"];
            if(j.at("version")!=(inlet?3:2) || !points.is_array() || points.size()<3 || points.size()>16)
                throw std::runtime_error("invalid lake footprint");
            for(auto& point:points){
                if(!point.is_array() || point.size()!=2 || !point[0].is_number() || !point[1].is_number())
                    throw std::runtime_error("invalid lake point");
                s.footprint.emplace_back(point[0].get<float>(),point[1].get<float>());
            }
        }else if(j.at("version")!=1)throw std::runtime_error("unsupported basic water version");
        if (j.contains("enabled")) {
            if (!j["enabled"].is_boolean()) throw std::runtime_error("basic water enabled requires boolean");
            s.enabled=j["enabled"].get<bool>();
        }
        auto vector=[&](const char* key,glm::vec3& value) {
            if (!j.contains(key)) return;
            const auto& a=j[key]; if (!a.is_array() || a.size()!=3) throw std::runtime_error("basic water requires three-vector");
            for (unsigned i=0;i<3;++i) { if (!a[i].is_number()) throw std::runtime_error("basic water vector requires numbers"); value[i]=a[i].get<float>(); }
        };
        if(inlet)vector("mouthFlow",s.mouthFlow);
        vector("halfExtents",s.halfExtents);vector("color",s.color);vector("flow",s.flow);
        for (auto item : {std::pair<const char*,float*>{"waveAmplitude",&s.waveAmplitude},
            {"wavelength",&s.wavelength},{"waveSpeed",&s.waveSpeed},{"opacity",&s.opacity},{"density",&s.density}})
            if (j.contains(item.first)) { if (!j[item.first].is_number()) throw std::runtime_error("basic water parameter requires number"); *item.second=j[item.first].get<float>(); }
        if (!ValidateBasicWater(s,error)) return false;
        out=s;error.clear();return true;
    } catch (const std::exception& e) {error=e.what();return false;}
}
BasicWaterSample SampleBasicWater(const std::vector<BasicWaterInstance>& waters,
                                 glm::vec3 center, glm::vec3 up, float halfHeight, float radius) {
    BasicWaterSample result;
    if (!Finite(center) || !Finite(up) || glm::length(up)<1e-6f ||
        !std::isfinite(halfHeight) || halfHeight<0 || !std::isfinite(radius) || radius<=0) return result;
    up=glm::normalize(up);
    // Bounded centre-line quadrature of the capsule envelope, independent of
    // world Y. This is swimming occupancy, not a displaced-volume calculation.
    constexpr unsigned samples=17;
    const float extent=halfHeight+radius;
    for (const auto& w:waters) if (w.settings.enabled) {
        unsigned wet=0;
        for (unsigned i=0;i<samples;++i)
            wet+=Inside(w,center+up*(extent*(2*(float(i)+.5f)/samples-1)));
        const float fraction=float(wet)/samples;
        // Overlapping prescribed water does not double buoyancy or currents.
        if (fraction>result.immersion) {
            const auto& s=w.settings;
            auto velocity=s.flow;
            if(s.blendDistance>0 && s.footprint.size()==4){
                auto p=glm::inverse(w.rotation)*(center-w.position);
                float distance=glm::dot(s.EdgePlane(3),glm::vec3(p.x,p.z,1));
                velocity=glm::mix(s.mouthFlow,s.flow,glm::smoothstep(0.f,s.blendDistance,distance));
            }
            result={fraction,s.density,w.rotation*velocity};
        }
    }
    return result;
}
std::vector<glm::vec2> BasicWaterOpticalPaths(const std::vector<BasicWaterInstance>& waters,
    const glm::mat4& view,const glm::mat4& projection,unsigned columns,unsigned rows) {
    if (!columns || !rows || columns>256 || rows>256) return {};
    std::vector<glm::vec2> result(size_t(columns)*rows,glm::vec2(0));
    const glm::mat4 inverse=glm::inverse(projection*view);
    for (unsigned y=0;y<rows;++y) for (unsigned x=0;x<columns;++x) {
        glm::vec2 uv((x+.5f)/columns,(y+.5f)/rows);
        auto a=inverse*glm::vec4(uv*2.f-1.f,-1,1),b=inverse*glm::vec4(uv*2.f-1.f,1,1);
        if (std::abs(a.w)<1e-12f || std::abs(b.w)<1e-12f) continue;
        const glm::vec3 start=glm::vec3(a)/a.w,end=glm::vec3(b)/b.w;
        const float distance=glm::length(end-start);if (!(distance>0)) continue;
        const auto direction=(end-start)/distance;
        float first=distance,last=0;
        bool polygon=false;
        for (const auto& w:waters) if (w.settings.enabled) {
            if(w.oceanRadius>0) {
                // Intersect the spherical shell and keep the nearest connected
                // interval, including a camera starting below the water layer.
                const auto p=glm::dvec3(start)-w.oceanCenter;
                const auto d=glm::normalize(glm::dvec3(direction));
                const double t=-glm::dot(p,d), r2=glm::dot(p+t*d,p+t*d);
                const double h2=w.oceanRadius*w.oceanRadius-r2;
                if(h2<=0)continue;
                double lo=std::max(0.,t-std::sqrt(h2)), hi=std::min(double(distance),t+std::sqrt(h2));
                const auto inner=w.oceanRadius-w.settings.halfExtents.y;
                if(double q=inner*inner-r2;q>0) {
                    const auto front=t-std::sqrt(q);
                    if(front>lo)hi=std::min(hi,front);
                    else lo=std::max(lo,t+std::sqrt(q));
                }
                if(lo<hi && lo<first){first=float(lo);last=float(hi);polygon=false;}
                continue;
            }
            const auto inv=glm::inverse(w.rotation);const auto p=inv*(start-w.position),d=inv*direction;
            const auto h=w.settings.halfExtents;const glm::vec3 lo(-h.x,-h.y,-h.z),hi(h.x,0,h.z);
            float enter=0,exit=distance;
            for (unsigned axis=0;axis<3;++axis) {
                if (std::abs(d[axis])<1e-8f) { if(p[axis]<lo[axis]||p[axis]>hi[axis]) {exit=-1;break;} }
                else {float u=(lo[axis]-p[axis])/d[axis],v=(hi[axis]-p[axis])/d[axis];
                    enter=std::max(enter,std::min(u,v));exit=std::min(exit,std::max(u,v));}
            }
            for(size_t i=0;i<w.settings.footprint.size() && exit>enter;++i){
                auto plane=w.settings.EdgePlane(i);
                float side=glm::dot(plane,glm::vec3(p.x,p.z,1));
                float slope=glm::dot(plane,glm::vec3(d.x,d.z,0));
                if(std::abs(slope)<1e-8f){if(side<0)exit=-1;}
                else if(slope>0)enter=std::max(enter,-side/slope);
                else exit=std::min(exit,-side/slope);
            }
            if(exit>enter){
                const bool patch=!w.settings.footprint.empty();
                const float tolerance=1e-5f*distance;
                if(polygon && patch && (std::abs(enter-last)<tolerance || std::abs(exit-first)<tolerance)){
                    first=std::min(first,enter);
                    last=std::max(last,exit);
                }else if(enter<first){
                    first=enter;last=exit;polygon=patch;
                }
            }
        }
        if(last>first)result[size_t(y)*columns+x]={first,last};
    }
    return result;
}
